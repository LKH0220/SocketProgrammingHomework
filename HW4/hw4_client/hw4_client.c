#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <pthread.h>
#include "Console.h"

#define SEARCH_WORD_SIZE 64

// 출력 색상 변경
#define C_RESET "\033[0m"
#define C_BLACK "\033[30m"
#define C_RED "\033[31m"
#define C_GREEN "\033[32m"
#define C_BLUE "\033[33m"
#define C_YELLOW "\033[34m"
#define C_WHITE "\033[37m"

void error_handling(char* message);
void* input_thread(void* arg);
void* output_thread(void* arg);

typedef struct thread_arg {
    int sock_fd;
} thread_arg;

//* data.txt에서 읽어온 단어 하나에 대한 정보를 저장하는 구조체
typedef struct word {
	int search_count;				// 검색 횟수
	char word[SEARCH_WORD_SIZE];	// 단어
} word;


int main(int argc, char* argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage : %s <IP> <Port>\n", argv[0]);
        exit(1);
    }

    //* 클라이언트 측 네트워크 연결 루틴
    int sock;
    struct sockaddr_in serv_addr;

    sock = socket(PF_INET, SOCK_STREAM, 0);
    if (sock == -1) {
        error_handling("socket() error");
    }

    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = inet_addr(argv[1]);
    serv_addr.sin_port = htons(atoi(argv[2]));

    if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) == -1) {
        error_handling("connect() error");
    }

    //* 입력 스레드와 출력 스레드 생성
    /*
    ! 입력 스레드의 역할
    * 1. 입력 스레드는 터미널로 데이터를 실시간으로 입력받음 (O)
        - esc키 누르면 프로그램 종료되도록 설정
        - backspace도 아스키 코드로 입력되기 때문에, 특수한 처리 해줘야 함
    * 2. 입력받은 데이터는 스레드 내의 search_word에 저장 (O)
    * 3. 현재 입력받은 search_word의 내용을 터미널에 출력 (O)
    * 4. search_word의 내용을 서버에 전송 ()
    
    ! 출력 스레드의 역할
    * 1. 서버에서 보낸 추천 검색어 리스트 수신
    * 2. 터미널에 해당 내용 출력 (출력 위치는 입력 스레드의 입력창과 겹치지 않도록 조정할 것)
    */

    pthread_t input_tid, output_tid;

    //* 입력 스레드
    thread_arg* input_thread_arg = malloc(sizeof(thread_arg));
    input_thread_arg->sock_fd = sock;
    pthread_create(&input_tid, NULL, input_thread, input_thread_arg);

    //* 출력 스레드
    thread_arg* output_thread_arg = malloc(sizeof(thread_arg));
    output_thread_arg->sock_fd = sock;
    pthread_create(&output_tid, NULL, output_thread, output_thread_arg);

    pthread_join(input_tid, NULL);  // 입력 스레드 종료 대기
    pthread_cancel(output_tid);     // 입력 스레드 종료되면 출력 스레드는 자동으로 종료

    close(sock);
    return 0;
}


//* 에러 처리용 함수
void error_handling(char* message) {
    fputs(message, stderr);
    fputc('\n', stderr);
    exit(1);
}


//* 사용자로부터 검색어를 입력받고, 화면상에 검색어를 출력하고 서버에 전송하는 스레드 함수
void* input_thread(void* arg) {
    //* argument 처리
    thread_arg* input_arg = (thread_arg*) arg;
    int sock = input_arg->sock_fd;
    free(arg);

    //* 터미널 초기 설정
    clrscr();               // 터미널 화면 지우기
    EnableCursor(0);        // 커서 비활성화
    PrintXY(1, 1, "Input >> ");
    PrintXY(0, 2, "-----------------------------------------");

    //* 터미널에서 한글자 단위로 입력받아 search_word에 저장
    char search_word[SEARCH_WORD_SIZE];   // 입력받은 문자열을 저장할 배열
    int input_len = 0;      // 입력받은 문자열의 길이 저장
    int ch;                 // 실시간으로 입력받은 문자 저장

    // 반복해서 문자를 입력받기
    while (1) {
        ch = getch();

        // ESC 키 눌렀을 경우 입력 종료 (반복문 탈출 조건)
        if (ch == 27) {
            break;
        }

        // Backspace 눌렀을 경우 처리 (문자열 길이가 0 이상일 때만 가능)
        //! 백스페이스 아스키코드 127 (왜 8이 아닌지는 모르겠음)
        if (ch == 127 && input_len > 0) {
            input_len--;                            // 입력된 문자 개수 1 줄이고
                search_word[input_len] = '\0';      // 해당 위치에 '\0' 넣기
        }

        // 일반적인 문자 (아스키코드 32 ~ 126에 해당) 입력 시 (최대 입력 문자열 길이 -1 넘으면 안됨)
        if ((ch >= 32 && ch <=126) && (input_len < SEARCH_WORD_SIZE - 1)) {
            search_word[input_len] = (char) ch;     // 버퍼에 입력받은 문자 char로 캐스팅해서 저장
            input_len++;                            // 문자열 길이 1 증가
            search_word[input_len] = '\0';          // 현재 문자열 위치에 '\0' 입력하기
        }

        //* 현재까지 입력한 검색어 터미널 상에 출력하기
        // 출력을 위해 터미널 사이즈 구하기
        int width = getWindowWidth();
        int height = getWindowHeight();

        PrintXY(10, 1, "%*s", width - 10, "");
        // 입력되는 부분 초기화해주기 (안해주니까 백스페이스 해도 안사라짐)
        PrintXY(10, 1, "%s", search_word);
        PrintXY(0, 2, "-----------------------------------------");

        //! 디버깅용 출력 (실시간 입력되는 문자 아스키 코드 확인)
        PrintXY(1, height - 1, "%*s", width, "");
        PrintXY(1, height - 1, C_RED "[DEBUG]" C_RESET " Input keys ASCII : %d", ch);

        //* 입력한 검색어 서버로 전송하기
        int write_len = input_len + 1;              // input_len+1인 이유는, 맨 뒤의 '\0'까지 보내주기 위함
        write(sock, &write_len, sizeof(int));       // 문자열 길이 전송
        write(sock, search_word, write_len);        // 문자열 전송

        //! 디버깅용 출력 (전송되는 search_word)
        PrintXY(1, height, "%*s", width, "");
        PrintXY(1, height, C_RED "[DEBUG]" C_RESET " send data to server : %s", search_word);
    } // while (1)

    //* 종료 시 터미널 마무리
    clrscr();       // 터미널 화면 지우기
    printf("프로그램 종료\n");

    return NULL;
}

//* 서버로부터 search_word와 관련된 검색어 목록(word_list)를 수신받고, 터미널에 출력하는 스레드 함수
void* output_thread(void* arg) {
    thread_arg* output_arg = (thread_arg*) arg;
    int sock = output_arg->sock_fd;
    free(arg);

    int read_len;

    while (1) {
        //* search_word에 매칭되는 단어 개수 전송받기
        int word_count;
        read_len = read(sock, &word_count, sizeof(int));
        if (read_len == -1) {
            perror("read() error : word_count");
            return NULL;
        }

        //* 터미널 관련 검색어 영역 청소하기
        for (int i = 3; i < getWindowHeight() - 1; i++) {
                PrintXY(1, i, "%*s", getWindowWidth(), "");
        }

        // 매칭되는 단어 있을 경우
        if (word_count > 0) {
            word word_list[word_count];

            int list_size = sizeof(word) * word_count;  // read()할 목표 바이트 수
            int total_read = 0;                         // 현재까지 읽어온 총 바이트 수
            int cur_read;                               // 한 번의 read()에서 읽어온 바이트 수

            //* word_list 수신받기
            while (total_read < list_size) {
                // 바이트 단위로 word_list 읽어오기
                cur_read = read(sock, (char*) word_list + total_read, sizeof(list_size - total_read));
                if(cur_read == -1) {
                    perror("read() error : word_list");
                }

                total_read += cur_read;
            }

            //* 수신받은 word_list 출력하기
            for (int i = 0; i < word_count; i++) {
                PrintXY(1, i + 3, "%s  %d", word_list[i].word, word_list[i].search_count);
            }
        } // if (word_count > 0)
    } // while (1)

    // 매칭되는 단어 없을 경우는 작업 없음

    return NULL;
}