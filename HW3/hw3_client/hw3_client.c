#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <linux/limits.h>

#define BUFFER_SIZE 4096
#define MAX_FILE_NUM 256
#define FILE_NAME_LENGTH 256

/* 클라이언트의 read() 요청 ID */
#define CLIENT_REQUEST_LS 1         // 현재 위치의 디렉토리/파일 목록 출력  
#define CLIENT_REQUEST_CD 2         // 특정 디렉토리의 위치로 이동
#define CLIENT_REQUEST_DOWNLOAD 3   // 현재 위치의 특정 파일을 다운로드
#define CLIENT_REQUEST_UPLOAD 4     // 현재 위치체 특정 파일을 업로드

#define min(a, b) ((a) < (b) ? (a) : (b))

//* 클라이언트의 요청을 송신할 때 사용할 구조체
typedef struct packet {
    int client_request_id;          // 클라이언트의 요청 id
    int data_size;                  // 뒤에 오는 데이터의 크기 (바이트 단위)
    char data[BUFFER_SIZE];         // 데이터
} packet;

//* 파일 하나의 데이터를 담을 구조체 (265 Bytes (= 1 + 8 + 256))
typedef struct file_info {
    char file_type;                     // d for directory, f for file (1 Byte)
    long file_size;                     // file size in byte (8 Bytes)
    char file_name[FILE_NAME_LENGTH];   // file name (256 Bytes)
} file_info;

//* 특정 경로의 파일 정보를 저장할 구조체 (클라이언트의 ls 호출 시 넘겨주는 데이터이기도 함)
typedef struct file_list {
    char current_path[PATH_MAX];    // 현재 경로를 저장 (4096 Bytes)
    int file_num;                   // files에서 유효한 file_info 데이터의 개수 (4 Bytes)
    file_info files[MAX_FILE_NUM];  // file_info 배열 (67,840 Bytes (= 265 * 256))
} file_list;

void error_handling(char* message) {
    fputs(message, stderr);
    fputc('\0', stderr);
    exit(1);
}

void print_menu() {
    printf("------------------------ <COMMAND> ------------------------\n");
    printf("1. >> ls                        : print current directory contents\n");
    printf("2. >> cd <file_index>           : change directory\n");
    printf("3. >> download <file_index>     : download file from server\n");
    printf("4. >> upload <file_name>        : upload file to server\n");
    printf("5. >> quit                      : disconnect from server and quit\n");
    printf("-----------------------------------------------------------\n");
    printf(">> ");
}

void print_file_list(file_list* fl) {
    printf("current_path : %s\n", fl->current_path);
    printf("file_num : %d\n", fl->file_num);
    printf("---------------------------------\n");
    for (int i = 0; i < fl->file_num; i++) {
        printf("[%d] %s | %ld \n", i, fl->files[i].file_name, fl->files[i].file_size);
    }
    printf("---------------------------------\n");
}

int main(int argc, char* argv[]) {
    // argument 에러 처리
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        exit(1);
    }

    int sock;
    struct sockaddr_in serv_addr;

    // socket()
    sock = socket(PF_INET, SOCK_STREAM, 0);
    if (sock == -1)
        error_handling("socket() error");

    // serv_addr 설정
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = inet_addr(argv[1]);
    serv_addr.sin_port = htons(atoi(argv[2]));

    // connect()
    if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) == -1)
        error_handling("connect() error");


    /* 반목문으로 메뉴 출력, 사용자로부터 입력 받기 */

    int request_id;
    file_list fl;
    char command[BUFFER_SIZE];

    while(1) {
        /* command 입력부 */
        print_menu();           // command 메뉴 출력
        fgets(command, sizeof(command), stdin);     // 사용자로부터 command 입력받기
        command[strlen(command) - 1] = '\0';        // 입력받은 command 마지막 개행문자 없애기wa
        if (strlen(command) == 0) continue;         // 아무것도 입력받지 않았을 경우 continue;

        char* cmd_ptr = strtok(command, " ");       // 첫 단어 (ls, cd, download, upload, quit) 포인터 반환
        char* cmd_arg = strtok(NULL, "");           // 나머지 argument 반환 (file_index 혹은 file_name)

        /* 입력받은 cmd_ptr에 따라 처리 */
        if (cmd_ptr != NULL) {
            //* ls의 경우
            if (strcmp(cmd_ptr, "ls") == 0) {
                request_id = CLIENT_REQUEST_LS;

                // ls 요청 전송
                if (write(sock, &request_id, sizeof(int)) != sizeof(int))
                    error_handling("write() error: request_id");

                // 서버로부터 데이터 읽어오기
                char* ptr = (char*) &fl;        // 바이트 단위로 조작하기 위한 포인터 변수 선언
                int read_len;

                read_len = read(sock, ptr, sizeof(fl.current_path));                    // fl.current_path 위치에 현재 주소 수신
                read_len += read(sock, ptr+read_len, sizeof(int));                      // fl.file_num 위치에 파일 개수 수신
                read_len += read(sock, ptr+read_len, fl.file_num * sizeof(file_info));  // fl.files[] 위치에 file_num 만큼 파일 목록 읽어오기

                // file_list 출력
                print_file_list(&fl);

                continue;
            }
            
            //* cd의 경우
            if (strcmp(cmd_ptr, "cd") == 0) {
                request_id = CLIENT_REQUEST_CD;

                // ls를 먼저 실행하지 않은 경우
                if (fl.file_num == 0) {
                    fprintf(stderr, "file_list가 비어 있습니다. 먼저 ls 커맨드를 입력하세요.\n");
                    continue;
                }
                
                // cd 이후에 아무것도 입력되지 않았을 경우
                if (cmd_arg == NULL) {
                    fprintf(stderr, "file_index를 입력하세요.\n");
                    continue;
                }

                int file_index = atoi(cmd_arg);     // string으로 입력받은 argument int로 변환

                // 해당 int 유효성 검사 (0 < file_index < file_num 이면서 file_type == 'd')
                if (file_index >= 0 && file_index < fl.file_num && fl.files[file_index].file_type == 'd') {
                    // cd 요청 전송
                    if (write(sock, &request_id, sizeof(int)) != sizeof(int))
                        error_handling("write() error: request_id");
                    if (write(sock, &file_index, sizeof(int)) != sizeof(int))
                        error_handling("write() error: file_index");
                }
                else {
                    fprintf(stderr, "file_index가 유효하지 않습니다.\n");
                }

                continue;
            }

            //* download의 경우
            if (strcmp(cmd_ptr, "download") == 0) {
                request_id = CLIENT_REQUEST_DOWNLOAD;

                // ls를 먼저 실행하지 않은 경우
                if (fl.file_num == 0) {
                    fprintf(stderr, "file_list가 비어 있습니다. 먼저 ls 커맨드를 입력하세요.\n");
                    continue;
                }
                
                // download 이후에 아무것도 입력되지 않았을 경우
                if (cmd_arg == NULL) {
                    fprintf(stderr, "file_index를 입력하세요.\n");
                    continue;
                }

                int file_index = atoi(cmd_arg);     // string으로 입력받은 argument int로 변환

                // file_index 유효성 검사 (0 < file_index < file_num 이면서 file_type == 'f')
                if (file_index >= 0 && file_index < fl.file_num && fl.files[file_index].file_type == 'f') {
                    // cd 요청 전송
                    if (write(sock, &request_id, sizeof(int)) != sizeof(int))
                        error_handling("write() error: request_id");
                    if (write(sock, &file_index, sizeof(int)) != sizeof(int))
                        error_handling("write() error: file_index");
                }
                else {
                    fprintf(stderr, "file_index가 유효하지 않습니다.\n");
                }

                int cur_read_byte;
                int total_read_byte = 0;
                long file_size;
                char buffer[BUFFER_SIZE];

                FILE* fp = fopen(fl.files[file_index].file_name, "wb");
                if (fp == NULL) {
                    perror("fopen() error");
                    fclose(fp);
                }

                // 파일 사이즈 수신
                cur_read_byte = read(sock, &file_size, sizeof(long));

                // 파일 데이터 수신
                while (total_read_byte < file_size) {
                    cur_read_byte = read(sock, buffer, min(file_size - total_read_byte, BUFFER_SIZE));
                    fwrite(buffer, 1, cur_read_byte, fp);
                    total_read_byte += cur_read_byte;
                }
                
                fclose(fp);
                printf("파일 다운로드 완료.\n");

                continue;
            }

            //* upload의 경우
            if (strcmp(cmd_ptr, "upload") == 0) {
                request_id = CLIENT_REQUEST_UPLOAD;
                // 현재 업로드를 위해 ">> upload sample.file"를 입력한 상태

                // argument로 받은 파일명 : cmd_arg가 pointing하고 있음
                char file_name[FILE_NAME_LENGTH];
                strcpy(file_name, cmd_arg);
                printf("file name : %s\n", file_name);

                //! 현재 "."에 해당 파일이 있는지 확인
                    // -> fopen() == NULL 이면 에러메시지 출력 후 continue
                    // 파일 크기 구하기 (fseek(), ftell())
                
                FILE* fp;

                if ((fp = fopen(file_name, "rb")) == NULL) {
                    perror("fopen() error");
                    continue;
                }

                //! 파일 유효하니 파일 업로드하겠다는 신호를 서버에 전송
                if (write(sock, &request_id, sizeof(int)) != sizeof(int))
                        error_handling("write() error: request_id");

                //* 서버측은 해당 신호 받고 파일 크기와 파일명 받을 준비

                //! 클라이언트는 서버에게 파일 크기와 파일명을 보냄

                // 파일 크기 전송
                long file_size;
                fseek(fp, 0, SEEK_END);
                file_size = ftell(fp);
                fseek(fp, 0, SEEK_SET);
                printf("request file size : %ld\n", file_size);

                write(sock, &file_size, sizeof(long));
                printf("file size sended\n");
            
                // 파일명 전송
                write(sock, file_name, FILE_NAME_LENGTH);
                printf("file name sended\n");

                //* 서버측은 전달받은 정보로 파일의 전체 경로를 만들어 스레드 생성, 해당 데이터들을 인자로 넘김
                
                long total_read_byte = 0;
                long cur_read_byte;
                char buffer[BUFFER_SIZE];

                //sleep(5);

                while (file_size > total_read_byte) {
                    cur_read_byte = fread(buffer, 1, BUFFER_SIZE, fp);
                    write(sock, buffer, cur_read_byte);
                    total_read_byte += cur_read_byte;
                    printf("file uploding... [%ld / %ld]\n", total_read_byte, file_size);

                    usleep(100 * 1000);
                }

                //! 파일 버퍼 크기 단위로 읽어서 서버로 전송하기
                
                printf("file upload complete\n");

                fclose(fp);
                continue;
            }

            //* quit의 경우
            if (strcmp(cmd_ptr, "quit") == 0) {
                break;

            }
        }

    }

    close(sock);
    return 0;
}
