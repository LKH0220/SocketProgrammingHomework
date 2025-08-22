#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/stat.h>

#define MAX_FILE_NUM 256
#define MAX_FILE_NAME_LENGTH 256
#define BUFFER_SIZE 1024
#define min(a, b) ((a) < (b) ? (a) : (b)) // C에 min()이 따로 없어서 매크로로 설정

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
    int client_socket;
    struct sockaddr_in server_address;

    if (argc != 3) {
        printf("Usage : %s <IP> <Port>\n", argv[0]);
        exit(1);
    }

    // socket()
    client_socket = socket(PF_INET, SOCK_STREAM, 0);
    if (client_socket == -1) {
        error_handling("socket() error");
    }

    // IP & port
    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    if (!inet_aton(argv[1], &server_address.sin_addr)) {
        error_handling("inet_aton() error");
    }
    server_address.sin_port = htons(atoi(argv[2]));

    // connect()
    if (connect(client_socket, (struct sockaddr*) &server_address, sizeof(server_address)) == -1) {
        error_handling("connect() error");
    }

    int file_num;                     // 서버로부터 전송받은 file_num를 저장할 변수
    struct file_info file_list[64];     // 서버로부터 전송받은 file_list를 저장할 배열

    while (1) {
        /* file_num, file_list 수신*/
        read(client_socket, &file_num, sizeof(int));  // file_num 수신
        // 파일 목록 크기는 file_num * sizeof(struct file_info)

        int total_byte = file_num * sizeof(struct file_info); // 받아야 하는 총 byte
        int total_recieved_byte = 0;                     // 현재까지 받은 byte
        char* ptr = (char*) file_list;                  // file_list의 시작지점을 기준으로 잡기, byte 단위로 조작하도록 char*

        while (total_recieved_byte < total_byte) {
            int cur_recieved_byte = read(client_socket, ptr + total_recieved_byte, total_byte - total_recieved_byte);
            // read()로 읽어오는 위치는 ptr 위치 + 현재까지 불러온 바이트 수를 추가 -> 이후에 읽어오는 데이터가 바로 뒤에 연속해서 저장됨
            // read()로 읽어오는 바이트 수는 총 읽어올 바이트 수 - 현재까지 읽어온 바이트 수
            if (cur_recieved_byte == -1) {
                error_handling("read(file_list) error");
            }
            total_recieved_byte += cur_recieved_byte;   // 읽어온 바이트 수 업데이트
        }

        /* 수신받은 file_list 화면상에 출력하기 */
        for (int i = 0; i < file_num; i++) {
            printf("[%d] File name : %s\tFile size : %ld bytes\n", i+1, file_list[i].file_name, file_list[i].file_size);
        }

        /* 파일명 사용자로부터 입력받기 */
        char input_file_name[MAX_FILE_NAME_LENGTH];
        printf("다운받을 파일명을 입력하세요. (대소문자 구분, 파일명만 작성)\n>> ");
        scanf("%s", input_file_name);
    
        /* 파일명 server에게 송신하기 */
        write(client_socket, input_file_name, sizeof(input_file_name));

        // 이 부분 개선점 -> 차라리 index만 int로 보내면, 서버쪽에서는 file_list[index]를 확인해서 파일명을 뽑는 방식이 더 낫다.

        /* 파일 존재 여부 server로부터 수신받기 */
        int file_exist;
        read(client_socket, &file_exist, sizeof(int));

        if (file_exist == 0) {
            printf("해당 파일명의 파일이 서버에 존재하지 않습니다.\n");
            continue;   // 루프 처음으로 돌아감 (서버도 파일 존재 X 시 루프 처음으로 돌아감)
        }
        printf("해당 파일명의 파일이 서버에 존재합니다.\n");

        /* 파일 수신부 */
        // 1. 서버에서 보낸 파일 크기 확인
        long receive_file_size;
        if (read(client_socket, &receive_file_size, sizeof(long)) == -1) {
            error_handling("read(receive_file_size) error");
        }
        printf("File size : %ld bytes\n", receive_file_size);
        // 굳이 파일 사이즈를 다시 전송받을 필요는 없다.
        // 이미 클라이언트 측에 file_list로 해당 파일에 대한 정보가 있으니, 그걸 이용해서 파일을 수신하도록 만드는게 더 낫다.


        // 2. 서버에서 보낸 파일 크기만큼 read하기
        FILE* fp = fopen(input_file_name, "wb");  // 입력한 파일명으로 파일 열기, 모드는 바이너리 쓰기
        if (fp == NULL) {
            error_handling("fopen() error");
        }

        long cur_file_read;
        long total_file_read = 0;
        char buffer[BUFFER_SIZE];

        while (receive_file_size > total_file_read) {
            cur_file_read = read(client_socket, buffer, min(receive_file_size - total_file_read, BUFFER_SIZE));   // 딱 파일 데이터만큼만 읽기
            if (cur_file_read == -1) {
                error_handling("read(file_data) error");
            }

            fwrite(buffer, 1, cur_file_read, fp);
            total_file_read += cur_file_read;
        }
        fclose(fp);
        printf("파일 다운로드 완료.\n");
    }

    close(client_socket);

    return 0;
}