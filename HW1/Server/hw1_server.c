#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/stat.h>

#define MAX_FILE_NUM 256
#define MAX_FILE_NAME_LENGTH 256    // 파일명 최대 길이
#define BUFFER_SIZE 1024    // 버퍼 사이즈 지정 (1KB)ß

// entry 하나의 파일 정보(파일명 & 파일 사이즈)를 저장하는 구조체
struct file_info {
    long file_size;             // 파일 크기, 바이트 단위로 저장
    char file_name[256];        // 파일 이름, 최대 256-byte
};

void error_handling(char* message) {
    fputs(message, stderr);
    fputc('\n', stderr);
    exit(1);
}

int main(int argc, char* argv[]) {
    int server_socket, client_socket;
    struct sockaddr_in server_address;
    struct sockaddr_in client_address;
    socklen_t client_address_size;

    if (argc != 2) {
        printf("Usage : %s <port>\n", argv[0]);
        exit(1);
    }

    // socket()
    server_socket = socket(PF_INET, SOCK_STREAM, 0);
    if (server_socket == -1) {
        error_handling("socket() error");
    }
    
    // IP & port 
    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = htonl(INADDR_ANY);
    server_address.sin_port = htons(atoi(argv[1]));

    // bind()
    if (bind(server_socket, (struct sockaddr*) &server_address, sizeof(server_address)) == -1) {
        error_handling("bind() error");
    }

    // listen()
    if (listen(server_socket, 10) == -1) {
        error_handling("listen() error");
    }

    // accept()
    client_address_size = sizeof(client_address);
    client_socket = accept(server_socket, (struct sockaddr*) &client_address, &client_address_size);
    if (client_socket == -1) {
        error_handling("accept() error");
    }
    printf("client accepted.\n");


    while(1) {
        /* 파일 목록 클라이언트에게 전송하기 */
        DIR* dir;                           // 디렉토리 포인터 선언
        struct dirent* entry;               // 파일 엔트리 포인터
        struct stat file_stat;              // 파일 정보 확인을 위한 stat 구조체
        int file_num = 0;                   // 읽어들인 파일 개수
        struct file_info file_list[MAX_FILE_NUM];     // 파일 정보를 저장할 구조체

        // 현재 디렉토리 (".") 열기
        dir = opendir("."); // 디렉토리 열기
        // opendir() 에러 처리
        if (dir == NULL) {
            error_handling("opendir() error");
        }
        
        // 엔트리 하나씩 확인해서 file_list 채우기
        while ((entry = readdir(dir)) != NULL && file_num < MAX_FILE_NUM) {
            // 현재 디렉토리와 상위 디렉토리는 무시 (continue)
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;  

            // stat() 실패 시 counitnue
            if (stat(entry->d_name, &file_stat) == -1) {
                continue;
            }
            
            // 일반 파일에 대해, 이름과 파일 크기를 file_list에 저장
            if (S_ISREG(file_stat.st_mode)) {
                strncpy(file_list[file_num].file_name, entry->d_name, MAX_FILE_NAME_LENGTH);   // 파일 이름 복사
                file_list[file_num].file_size = file_stat.st_size;            // 파일 크기 복사
                file_num++;
            }
        }

        closedir(dir);  // 디렉토리 목록 닫기

        /* 클라이언트에게 file_num와 file_list 송신 */
        write(client_socket, &file_num, sizeof(int)); // 파일 개수
        write(client_socket, file_list, sizeof(struct file_info) * file_num);  // 파일 정보 구조체
        // file_list 전송할 때, sizeof(file_info) * file_num 만큼만 보내야 받는 쪽에서도 그 크기를 특정 가능

        // 클라이언트에서는 파일 목록 확인하고 파일명 입력해서 서버에 송신

        /* 클라이언트로부터 파일명 수신 */
        char requested_file_name[256];  // 파일명 저장할 배열
        memset(requested_file_name, 0, sizeof(requested_file_name));
        int file_name_len = read(client_socket, requested_file_name, sizeof(requested_file_name));
        printf("요청받은 파일: <%s>\n", requested_file_name);    // 받은 파일 확인차 출력

        /* 파일 존재 확인 */
        FILE* fp;
        int file_exist;     // 파일 존재 여부를 나타내는 변수
        
        // 해당 파일명의 파일 없을 경우
        if((fp = fopen(requested_file_name, "rb")) == NULL) {   
            printf("요청받은 파일은 서버에 존재하지 않습니다.\n");
            file_exist = 0;
            write(client_socket, &file_exist, sizeof(int));     // 클라이언트에게 파일 없음 (0) 송신
            continue;
        }

        // 해당 파일명의 파일 있을 경우
        printf("요청받은 파일은 서버에 존재합니다.\n");
        file_exist = 1;
        write(client_socket, &file_exist, sizeof(int));          // 클라이언트에게 파일 있음 (1) 송신

        // 클라이언트에서는 파일 존재 여부 수신받고, 없을 경우 다시 파일명 입력 및 서버로 송신

        /* 파일 전송부 */
        // 1. 클라이언트로 파일의 크기를 먼저 보내, 클라이언트에서 읽을 바이트를 제한하도록 함
        long file_size;
        fseek(fp, 0, SEEK_END);
        file_size = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        write(client_socket, &file_size, sizeof(long));     // 파일 크기 송신
        
        // 2. fread()로 파일을 읽어, 클라이언트 측으로 파일을 전송
        // 주의할 점 : write()로 데이터를 보낼 때, fread로 읽은 만큼만 보낼 것
        long cur_file_read;         // fread()로 읽은 바이트 수
        long total_file_read = 0;   // 현재까지 읽은 바이트 수
        char buffer[BUFFER_SIZE];   // 파일 읽을 때 사용할 버퍼

        // 총 읽은 바이트 수가 파일 사이즈보다 작을 동안 파일 읽기 - 읽은만큼 write하기 반복
        while (file_size > total_file_read) {
            cur_file_read = fread(buffer, 1, BUFFER_SIZE, fp);
            write(client_socket, buffer, cur_file_read);
            total_file_read += cur_file_read;
        }
        fclose(fp);
        printf("파일 전송 완료.\n");
    }
    
    close(client_socket);
    close(server_socket);

    return 0;
}