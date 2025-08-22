#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <linux/limits.h>
#include <pthread.h>

#define BUFFER_SIZE 4096
#define MAX_FILE_NUM 256
#define FILE_NAME_LENGTH 256
#define MAX_CLIENT_NUM 100          // 임의로 설정한 최대 클라이언트 개수

/* 클라이언트의 read() 요청 ID */
#define CLIENT_REQUEST_LS 1         // 현재 위치의 디렉토리/파일 목록 출력  
#define CLIENT_REQUEST_CD 2         // 특정 디렉토리의 위치로 이동
#define CLIENT_REQUEST_DOWNLOAD 3   // 현재 위치의 특정 파일을 다운로드
#define CLIENT_REQUEST_UPLOAD 4     // 현재 위치체 특정 파일을 업로드

#define min(a, b) ((a) < (b) ? (a) : (b))

fd_set fds_read;

//* 클라이언트의 요청을 수신할 때 사용할 구조체
typedef struct packet {
    int client_request_id;          // 클라이언트의 요청 id
    int data_size;                  // 뒤에 오는 데이터의 크기 (바이트 단위)
    char data[BUFFER_SIZE];         // 데이터
} packet;

//* 클라이언트에 대해 개별적으로 유지해야하는 데이터를 저장한 구조체
// 배열로 선언 시 index와 클라이언트의 sd는 같지 않음
// sd_to_index() 함수를 사용해 sd에 맞는 index를 찾아서 써야함
typedef struct clnt_info {
    int clnt_sd;                    // client의 소켓 디스크립터
    struct sockaddr_in clnt_addr;   // client의 주소
    char clnt_path[PATH_MAX];       // client가 현재 탐색중인 경로 (처음 클라이언트 연결 시 ".")
} clnt_info;

//* 파일 하나의 데이터를 담을 구조체 (265 Bytes (= 1 + 8 + 256))
typedef struct file_info {
    char file_type;                     // d for directory, f for file (1 Byte)
    long file_size;                     // file size in byte (8 Bytes)
    char file_name[FILE_NAME_LENGTH];   // file name (256 Bytes)
} file_info;
//! -> file_name이 실제 파일 이름 쓰는 크기보다 너무 큰 듯...

//* 특정 경로의 파일 정보를 저장할 구조체 (클라이언트의 ls 호출 시 넘겨주는 데이터이기도 함)
// write() 할 땐 sizeof(file_list.current_path) + sizeof(file_num) + file_num * sizeof(file_info) 크기만 전송할 것
typedef struct file_list {
    char current_path[PATH_MAX];    // 현재 경로를 저장 (4096 Bytes)
    int file_num;                   // files에서 유효한 file_info 데이터의 개수 (4 Bytes)
    file_info files[MAX_FILE_NUM];  // file_info 배열 (67,840 Bytes (= 265 * 256))
} file_list;
//! -> current_path와 files의 크기가 실제 사용하는 용량에 비해 너무 크다... 최적화 할 수 있는 방법을 찾아야 할 듯
//! -> current_path도 개별적으로 전송하는 방식은 어떨까? 
    // int current_path_length를 하나 앞에 붙여서 경로 길이 읽고, 그 경로 길이만큼 데이터를 읽으면 경로만큼만 보낼 수 있을 것 같은데

typedef struct thread_arg {
    int sd;
    char file_path[PATH_MAX];
    long file_size;
} thread_arg;


//* sd로 clients[index]의 index를 찾는 명령어
// 인자로는 선언된 clients[0]의 주소와 index로 변환하기 원하는 sd를 받음
// 반복문으로 clients 배열을 탐색하며 index번째의 client의 sd와 입력받은 sd가 같을 경우 해당 index를 반환
int sd_to_index(clnt_info* clients, int sd) {
    for (int index = 0; index < MAX_CLIENT_NUM; index++) {
        if (sd == clients[index].clnt_sd) 
            return index;
    }

    return -1;      // 해당 sd에 해당하는 index가 없을 경우
}

//* 현재 경로에서의 file_list를 만드는 함수
// 인자로는 file_list의 포인터를 받음 (해당 위치의 file_list 구조체에 직접 기입)
void make_file_list (file_list* fl) {
    DIR* dir;                           // 디렉토리 포인터 선언
    struct dirent* entry;               // 파일 엔트리 포인터
    struct stat st;                     // 파일 정보 확인을 위한 stat 구조체
    int file_num = 0;                   // 읽어들인 파일 개수

    dir = opendir (fl->current_path);
    if (dir == NULL) {
        perror("opendir() error");
        return;
    }

    while ((entry = readdir(dir)) != NULL) {
        /* 파일명이 "." 혹은 ".."인 경우는 예외케이스로 다루기 */
        // "."의 경우는 그냥 continue; (굳이 현재 경로를 list에 포함시킬 필요 없음)
        if (strcmp(entry->d_name, ".") == 0)
            continue;

        // 현재 path가 "."라면, ".."는 file_list에 포함시켜서는 안됨 (그 이상 올라갈 수 없기 때문)
        if (strcmp(fl->current_path, ".") == 0 && strcmp(entry->d_name, "..") == 0)
            continue;
        // 그 외의 경우에는 ".."는 file_list에 포함될 것

        /* stat()으로 파일 정보 확인하기 */
        // 전체 파일명 만들기
        // "현재 경로"/"파일명" 형태로 만들어서 stat()에 사용
        char entry_path[PATH_MAX];
        snprintf(entry_path, sizeof(entry_path), "%s/%s", fl->current_path, entry->d_name);
        
        // 만들어진 파일명으로 stat() 호출하기 + 에러 처리
        if (stat(entry_path, &st) == -1) {
            perror("stat() error");
            continue;
        }

        /* 파일 정보 기록하기 */
        // 현재 엔트리가 디렉토리인지 확인
            // 디렉토리의 경우 : file_type = 'd', file_size는 0으로 기입
        if (S_ISDIR(st.st_mode)) {
            fl->files[file_num].file_type = 'd';
            fl->files[file_num].file_size = 0;
        }
        // 파일의 경우 : file_type = 'f', file_size 기입
        else {
            fl->files[file_num].file_type = 'f';
            fl->files[file_num].file_size = st.st_size;
        }

        // file_name 기입
        strncpy(fl->files[file_num].file_name, entry->d_name, FILE_NAME_LENGTH);

        file_num++;
    }

    // 현재 경로의 총 파일 개수 기입
    fl->file_num = file_num;

    return;
}

void error_handling(char* message) {
    fputs(message, stderr);
    fputc('\0', stderr);
    exit(1);
}

//* 클라이언트의 파일 다운로드를 담당하는 thread 함수
void* file_download_thread(void* arg) {
    thread_arg* download_arg = (thread_arg*) arg;
    int sd = download_arg->sd;
    char file_path[PATH_MAX];
    strcpy(file_path, download_arg->file_path);
    
    printf("[clnt %d] file_path : %s\n", sd, file_path);      // 파일 열기 전 경로 확인

    // 파일 열기
    FILE* fp = fopen(file_path, "rb");
    if (fp == NULL) {
        perror("fopen() error");
        free(arg);
        return NULL;
    }

    // 파일 사이즈 확인
    long file_size;
    fseek(fp, 0, SEEK_END);
    file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    write(sd, &file_size, sizeof(long));                    // 파일 크기 송신
    /*
    ! 사실 일반적인 경우라면 파일 사이즈를 보내지 않아도 되지만, 
    ! 만약 클라이언트측이 cd를 한 이후에 ls를 하지 않고 바로 download <index>와 같은 식으로 접근하게 되면,
    ! 클라이언트 측에서 기억하는 file_list와 꼬여 데이터 사이즈를 착각할 수 있기 때문에 명시적으로 file_size를 전송
    */

    // 읽은 바이트 수의 합이 파일 사이즈보다 작을 동안 반복
    long cur_file_read;
    long total_file_read = 0;
    char buffer[BUFFER_SIZE];

    while (total_file_read < file_size) {
        cur_file_read = fread(buffer, 1, BUFFER_SIZE, fp);  // 파일로부터 내용 읽어 버퍼에 저장
        write(sd, buffer, cur_file_read);                   // 읽은 내용 그대로 클라이언트에게 전송
        total_file_read += cur_file_read;                   // 방금 읽은 바이트 수를 총 읽은 바이트 수에 합산
        printf("[clnt %d] file downloading... [%ld / %ld]\n", sd, total_file_read, file_size);

        usleep(100 * 1000); // 파일 전송 시간 늘리기용 (동시 처리 테스트)
    }

    // 파일 닫기
    fclose(fp);

    // 파일 전송 완료 메시지 출력
    printf("[clnt %d] file download complete.\n", sd);

    free(arg);
    return NULL;
}

void* file_upload_thread(void* arg) {
    thread_arg* upload_arg = (thread_arg*) arg;
    int sd = upload_arg->sd;
    long file_size = upload_arg->file_size;

    printf("[clnt %d] thread argument check, file_size : %ld\n", sd, file_size);
    printf("[clnt %d] thread argument check, file_path : %s\n", sd, upload_arg->file_path);

    FILE* fp = fopen(upload_arg->file_path, "wb");
    if (fp == NULL) {
        perror("fopen() error");
        free(arg);
        return NULL;
    }
    
    long total_file_read = 0;
    char buffer[BUFFER_SIZE];
    long acutal_write_byte = 0;

    while (file_size > total_file_read) {
        long target_read_byte = min(BUFFER_SIZE, file_size - total_file_read);
        long cur_read_byte = 0;

        while (cur_read_byte < target_read_byte) {
            long temp_read_byte = read(sd, buffer+cur_read_byte, target_read_byte - cur_read_byte);
            if (temp_read_byte == -1) {
                perror("read() error");
                fclose(fp);
                free(arg);
                return NULL;
            }
            if  (temp_read_byte == 0) {
                fprintf(stderr, "socket closed! unexpected error\n");
                fclose(fp);
                free(arg);
                return NULL;
            }
            cur_read_byte += temp_read_byte;
        }
        total_file_read += cur_read_byte;
        printf("[clnt %d] file data received... [%ld / %ld]\n", sd, total_file_read, file_size);

        acutal_write_byte += fwrite(buffer, 1, cur_read_byte, fp);
        printf("[clnt %d] file data writing... [%ld / %ld]\n", sd, acutal_write_byte, file_size);
    }
    
    printf("[clnt %d] file upload complete\n", sd);

    fclose(fp);
    free(arg);
    printf("upload thread closed\n");

    FD_SET(sd, &fds_read);
    return NULL;
}

int main(int argc, char* argv[]) {
    // argument 에러 처리
    if (argc != 2) {
        printf("Usage : %s <port>\n", argv[0]);
        exit(1);
    }

    int serv_sock;
    int clnt_sock;
    struct sockaddr_in serv_addr;
    struct sockaddr_in clnt_addr;
    socklen_t addr_size = sizeof(clnt_addr);
    fd_set fds_read_copy;

    
    int fd_max, fd_num;
    int read_len;
    char buffer[BUFFER_SIZE];

    packet recv_packet;                 // 클라이언트로부터 받은 패킷을 임시로 저장할 패킷

    clnt_info clients[MAX_CLIENT_NUM];  // 클라이언트의 정보들(sd, addr, cur_path)을 저장하는 배열
    // clients의 clnt_sd 전부 -1로 초기화
    for (int i = 0; i < MAX_CLIENT_NUM; i++) {
        clients[i].clnt_sd = -1;
    }
    
    // socket()
    serv_sock = socket(PF_INET, SOCK_STREAM, 0);    // IPv4, TCP
    if (serv_sock == -1)
        error_handling("socket() error");

    // serv_addr 설정
    memset(&serv_addr, 0, sizeof(serv_addr));            // 구조체 serv_addr의 모든 바이트 0으로 초기화
    serv_addr.sin_family = AF_INET;                      // IPv4
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);       // IP 설정 (모든 IP 접속 수락)
    serv_addr.sin_port = htons(atoi(argv[1]));           // port 설정
    
    // bind()
    if (bind(serv_sock, (struct sockaddr*) &serv_addr, sizeof(serv_addr)) == -1)
        error_handling("bind() error");

    // listen()
    if (listen(serv_sock, 5) == -1)
        error_handling("listen() error");

    FD_ZERO(&fds_read);             // fds_read 초기화
    FD_SET(serv_sock, &fds_read);   // fds_read에 serv_sock을 등록. serv_sock -> 관찰 대상
    fd_max = serv_sock;             // 현재 fd 값 중 최대치 : serv_sock

    while (1) {
        fds_read_copy = fds_read;   // fds_read_copy에 fds_read 복사 (fds_read_copy 는 select 사용을 위한 소모성 fd_set)

        // select()
        fd_num = select(fd_max+1, &fds_read_copy, 0, 0, NULL);
        
        // select() error -> break
        if (fd_num == -1) {
            break;  
        }

        // fds_read_copy 순환하면서 신호를 보낸 socket 찾기
        for (int i = 0; i < fd_max + 1; i++) {
            if (FD_ISSET(i, &fds_read_copy)) {      // i번 fd가 신호를 보낸 fd일 경우 FD_ISSET이 1 반환 (TRUE)

                //* case : serv_sock -> new client connect request -> accept()
                if (i == serv_sock) {
                    clnt_sock = accept(serv_sock, (struct sockaddr*) &clnt_addr, &addr_size);
                    // accept() 에러 처리
                    if (clnt_sock == -1) {
                        perror("accept() error!");
                        continue;
                    }
                    
                    // 새로운 클라이언트 accept() -> clients[]의 빈 공간 찾고 해당 공간에 클라이언트 내용 채우기
                    int client_registered = 0;      // clients[]에 새로운 클라이언트 등록 성공 시 1
                    for (int i = 0; i < MAX_CLIENT_NUM; i++) {
                        if (clients[i].clnt_sd == -1) {             // clnt_sd 값이 -1이라는 건 해당 위치(clients[i])를 사용하는 클라이언트가 없음을 의미함
                            clients[i].clnt_sd = clnt_sock;         // 연결된 클라이언트 소켓 저장
                            clients[i].clnt_addr = clnt_addr;       // 연결된 클라이언트 IP 주소 저장
                            strcpy(clients[i].clnt_path, ".");      // 연결된 클라이언트의 경로 지정 (초기값은 ".")
                            client_registered = 1;                  // clients[]에 새로운 클라이언트 등록 완료
                            break;
                        }
                    }

                    // 만약 clients[]에 등록 실패 시 (clients[]가 전부 채워져 있을 경우) 에러 처리
                    if (client_registered == 0) {
                        fprintf(stderr, "Too many clients! Client registering failed!\n");
                        close(clnt_sock);
                        continue;
                    }

                    // clients[]에 등록 성공 시 fds_read에 현재 클라이언트 소켓 추가, fd_max 업데이트 해주기
                    FD_SET(clnt_sock, &fds_read);
                    if (fd_max < clnt_sock)
                        fd_max = clnt_sock;

                    printf("New client connected : %d\n", clnt_sock);
                }

                //* case : clnt_sock 중 하나
                else {
                    /*
                    ! client의 요청을 처리하는 부분
                    * client의 요청은 다음 4가지 ID로 정의되어 있음
                    - 1 : CLIENT_REQUEST_LS (현재 경로에서의 파일 리스트 출력하기)
                    - 2 : CLIENT_REQUEST_CD (특정 경로로 이동하기)
                    - 3 : CLIENT_REQUEST_DOWNLOAD (현재 경로의 특정 파일 다운로드하기)
                    - 4 : CLIENT_REQUEST_UPLOAD (현재 경로에 파일 업로드하기)

                    TODO : 일단 가장 먼저 sizeof(int) 만큼만 read해서 어떤 목적의 요청인지 확인하기
                    ? Case : 1 (LS) -> client의 current_path를 기준으로 file_list 생성 후 송신
                        LS의 경우 추가로 데이터 받을게 없음
                        서버에서 make_file_list() 호출해서 해당 file_list 생성
                        만들어진 file_list를 client에 write()
                        - 클라이언트 측에서는 file_list 구조체 특성에 맞게 데이터 해석

                    ? Case : 2 (CD)
                        CD는 뒤에 file_list 기준의 index(int)가 추가로 수신받음
                        - 이 index의 유효성(file_num보다 작고, 해당 index의 file이 디렉토리가 맞는지 등)은 클라이언트 측에서 미리 확인하고 넘기기
                        서버에서는 현재 위치에서의 file_list를 만들고, file_list.files[index]의 이름을 확인해서 clients[i].clnt_path에 추가하기
                        예시) 현재 위치가 "." 이고 file_list.files[2].file_name이 temp일 때, 현재 클라이언트의 경로를 "./temp" 와 같이 업데이트

                    ? Case : 3 (DOWNLOAD)
                        DOWNLOAD는 뒤에 file_list 기준의 index(int) 추가로 수신받음
                        file_list를 생성해 해당 index의 파일명을 확인
                        clients[sd_to_index(clients, i)].clnt_path에 파일명을 추가하여 파일의 경로를 생성
                        스레드를 생성해서 해당 파일 데이터를 클라이언트에 송신

                    ? Case : 4 (UPLOAD)
                        UPLOAD는 이후 파일 크기, 파일명 수신
                        현재 클라이언트의 경로에 파일명을 추가해서 최종적으로 파일 경로 생성
                        thread 파일 데이터를 전송받는 부분은 개별적으로 진행
                        thread에 파일 경로, 파일 크기 인자로 넘기기
                            thread에서는 생성한 파일 경로로 파일 열고, 
                            buffer 사이즈 단위로 클라이언트의 데이터를 전송받고,
                            전송받은 데이터를 반복적으로 파일에 쓰기
                    
                    */

                    int clnt_index = sd_to_index(clients, i);       // sd(i)를 기준으로 clients[]에 등록해놓은 index 찾기
                    int clnt_request_id = 0;                        // 클라이언트의 요청 식별자를 기록할 변수

                    read_len = read(i, &clnt_request_id, sizeof(int));

                    // read() 에러 발생 시 처리
                    if (read_len == -1) {
                        perror("read() error");
                        close(i);                                       // 소켓 닫기
                        FD_CLR(i, &fds_read);                           // fds_read에서 소켓 지우기
                        clients[clnt_index].clnt_sd = -1;  // clients의 공간 비우기 (sd만 -1로 해주면 됨, 나머지는 덮어씌워지는 데이터)
                        continue;
                    }
                    
                    // 클라이언트 연결 종료 처리 (클라이언트 자리 정리는 에러 발생 시와 동일)
                    if (read_len == 0) {
                        printf("Client %d disconnected.\n", i);
                        close(i);
                        FD_CLR(i, &fds_read);
                        clients[clnt_index].clnt_sd = -1;
                        continue;
                    }

                    file_list clnt_file_list;
                    int file_index;
                    char cd_file_name[FILE_NAME_LENGTH];
                    char temp_path[PATH_MAX];
                    pthread_t tid[MAX_CLIENT_NUM];

                    /* read_len이 양수일 때 (즉, client_request_id가 정상적으로 전달되었을 때) */
                    switch (clnt_request_id) {
                        case CLIENT_REQUEST_LS : 
                            printf("[clnt %d] ls request.\n", i);
                            strcpy(clnt_file_list.current_path, clients[clnt_index].clnt_path);     // clnt_file_list의 path에 clients에 등록된 클라이언트의 현재 경로를 복사
                            make_file_list(&clnt_file_list);    // clients에 등록된 현재 경로에서 file_list 만들기
                            write(i, &clnt_file_list, sizeof(clnt_file_list.current_path) + sizeof(clnt_file_list.file_num) + clnt_file_list.file_num * sizeof(file_info));
                            // write size는 clnt_file_list의 실질적 크기 (4096 + 4 + 파일 개수 * file_info 개수)
                            break;
                        
                        case CLIENT_REQUEST_CD : 
                            printf("[clnt %d] cd request.\n", i);
                            /* 참고할 수 있게 즉석해서 file_list 하나 작성하기 */
                            strcpy(clnt_file_list.current_path, clients[clnt_index].clnt_path);
                            
                            printf("[clnt %d] current path : %s\n", i, clients[clnt_index].clnt_path);// 현재 path 출력

                            make_file_list(&clnt_file_list);
                            
                            /* 클라이언트로부터 추가로 index 하나 받고, 해당 index 참조해서 어떤 파일인지 추적*/
                            read(i, &file_index, sizeof(int));          // int 하나 읽어오기 (file_index에 대한 정보)
                            strcpy(cd_file_name, clnt_file_list.files[file_index].file_name);     // 해당 file_index 번째의 파일 이름 확인
                            printf("[clnt %d] Requested file name : %s\n", i, cd_file_name);

                            // 해당 파일이 directory가 맞는지 확인
                            if (clnt_file_list.files[file_index].file_type != 'd') {     // 파일이 디렉토리가 아닐 경우
                                fprintf(stderr, "Requested file is not a directory\n");
                                break;
                            }

                            // 하위 디렉토리(폴더)인 경우, 폴더명을 현재 경로에 %s/%s 형태로 추가하기
                            strcpy(temp_path, clients[clnt_index].clnt_path);
                            if (strcmp(cd_file_name,"..") != 0) {
                                snprintf(clients[clnt_index].clnt_path, sizeof(clients[clnt_index].clnt_path), "%s/%s", temp_path, cd_file_name);
                            }
                            // 해당 파일이 ".." (상위 폴더)일 경우 맨뒤의 '/' 를 '\0'으로 바꾸면 상위 폴더 경로명이 됨
                            else {
                                char* ptr = strrchr(clients[clnt_index].clnt_path, '/');    // 경로에서 맨 뒤의 '/' 위치를 반환
                                *ptr = '\0';    // 해당 위치에 '\0' 삽입
                            }

                            printf("[clnt %d] current path : %s\n", i, clients[clnt_index].clnt_path);// 현재 path 출력
                            break;
                        
                        case CLIENT_REQUEST_DOWNLOAD :
                            printf("[clnt %d] download request.\n", i);
                            /* 참고할 수 있게 즉석해서 file_list 하나 작성하기 */
                            strcpy(clnt_file_list.current_path, clients[clnt_index].clnt_path);
                            make_file_list(&clnt_file_list);
                            
                            /* 클라이언트로부터 추가로 index 하나 받고, 해당 index 참조해서 어떤 파일인지 추적*/
                            read(i, &file_index, sizeof(int));
                            strcpy(cd_file_name, clnt_file_list.files[file_index].file_name);     // 해당 file_index 번째의 파일 이름 확인
                            printf("[clnt %d] requested file name : %s\n", i, cd_file_name);

                            // 해당 파일이 일반 파일인지 확인
                            if (clnt_file_list.files[file_index].file_type != 'f') {     // 일반 파일이 아닐 경우
                                fprintf(stderr, "requested file is not a regular file\n");
                                break;
                            }

                            // 일반 파일이 맞을 경우

                            // file_download_thread() 호출, 인자로는 file_path와 sd를 넘기기
                            thread_arg* download_arg = malloc(sizeof(thread_arg));  //! 잊지 말고 thread에서 free()하기
                            download_arg->sd = i;
                            snprintf(download_arg->file_path, sizeof(download_arg->file_path), "%s/%s", clients[clnt_index].clnt_path, clnt_file_list.files[file_index].file_name);

                            pthread_create(&tid[clnt_index], NULL, file_download_thread, (void*) download_arg);  //! 이 시점에 thread 생성
                            pthread_detach(tid[clnt_index]);
                            
                            // 해당 thread는 pthread_detach()로 종료하자마자 알아서 리소스 해제하기 
                            // (pthread_join()을 하면 해당 thread 종료를 기다리느라 main thread가 pending됨)

                            break;
                        
                        case CLIENT_REQUEST_UPLOAD :
                            printf("[clnt %d] upload request.\n", i);

                            thread_arg* upload_arg = malloc(sizeof(thread_arg));
                            upload_arg->sd = i;

                            //* 파일 크기 수신
                            read(i, &upload_arg->file_size, sizeof(long));
                            printf("[clnt %d] requested file size : %ld\n", i, upload_arg->file_size);
                            
                            //* 파일명 수신
                            char upload_file_name[BUFFER_SIZE];
                            read(i, &upload_file_name, FILE_NAME_LENGTH);
                            printf("[clnt %d] requested file name : %s\n" , i, upload_file_name);

                            //* 경로를 포함한 파일명 만들고 arg 구조체에 넣기
                            snprintf(upload_arg->file_path, sizeof(upload_arg->file_path), "%s/%s", clients[clnt_index].clnt_path, upload_file_name);

                            //* file_upload_thread() 호출, 인자로 file_path와 file_size, sd 넘기기
                            //! 넘기기 전에 클라이언트의 소켓을 fd_set에서 없애기
                            //! thread의 데이터 업로드가 다 끝나면 다시 클라이언트 소켓을 fd_set에 등록하기
                            FD_CLR(i, &fds_read);

                            pthread_create(&tid[clnt_index], NULL, file_upload_thread, (void*) upload_arg);     //! 이 시점에 thread 생성
                            pthread_detach(tid[clnt_index]);

                            /*
                            //* 파일 크기 수신
                            long file_size;
                            read(i, &file_size, sizeof(long));
                            printf("[clnt %d] requested file size : %ld\n" , i, file_size);
                            
                            //* 파일명 수신
                            char upload_file_name[BUFFER_SIZE];
                            read(i, &upload_file_name, FILE_NAME_LENGTH);
                            printf("[clnt %d] requested file name : %s\n" , i, upload_file_name);

                            //* 전체 파일 경로 생성
                            char file_path[PATH_MAX];
                            snprintf(file_path, sizeof(file_path), "%s/%s", clients[clnt_index].clnt_path, upload_file_name);
                            printf("[clnt %d] requested file path : %s\n" , i, file_path);

                            //* 생성한 파일 경로로 파일 열기 (바이너리 쓰기 모드)
                            FILE* fp = fopen(file_path, "wb");
                            if (fp == NULL) {
                                perror("fopen() error");
                                break;
                            }

                            //* 전달받은 파일 크기에 도달할 때 까지 반복해서 읽기
                            long total_file_read = 0;       // 총 읽은 바이트 수를 기록할 변수
                            char buffer[BUFFER_SIZE];       // read()로 읽어온 내용을 잠시 저장할 버퍼
                            long cur_read_byte;

                            while (file_size > total_file_read) {
                                long target_read_byte = min(BUFFER_SIZE, file_size - total_file_read);      // 목표로 하는 읽기 바이트 수 (마지막 패킷에서 과수신)

                                // 파일 읽어오기
                                cur_read_byte = read(i, buffer, target_read_byte);
                                // read() 에러 처리
                                if (cur_read_byte == -1) {
                                    perror("read() error");
                                    fclose(fp);
                                    break;
                                }
                                // client close() 처리
                                if  (cur_read_byte == 0) {
                                    fprintf(stderr, "socket closed! unexpected error\n");
                                    fclose(fp);
                                    break;
                                }
                                
                                // 파일에 쓰기
                                fwrite(buffer, 1, cur_read_byte, fp);

                                // 총 읽어온 파일 크기에 방금 읽어온 바이트 수 더하기
                                total_file_read += cur_read_byte;
                            }

                            printf("[clnt %d] file upload complete\n", i);

                            fclose(fp);
                            */
                            break;
                        
                        default : 
                            // 정의되지 않은 접근
                            break;
                    }
                }
            }
        }
    }

    close(serv_sock);

    return 0;
}
