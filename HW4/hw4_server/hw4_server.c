#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <pthread.h>

#define SEARCH_WORD_SIZE 64			// 검색어 길이는 최대 63글자 (마지막 글자는 '\0')
#define WORD_CNT_MAX 300			// 관련 검색어는 최대 300개까지만 관리
#define FILE_NAME "data.txt"		// 관련 검색어 찾을 파일

// 출력 색상 변경
#define C_RESET "\033[0m"
#define C_BLACK "\033[30m"
#define C_RED "\033[31m"
#define C_GREEN "\033[32m"
#define C_BLUE "\033[33m"
#define C_YELLOW "\033[34m"
#define C_WHITE "\033[37m"

// 두 값 중 작은 값을 반환하는 매크로
#define min(a, b) ((a) < (b) ? (a) : (b))

// 사용자 정의 함수
void error_handling(char* message);
void* thread_function(void* arg);
int compare_function(const void* a, const void* b);

//* data.txt에서 읽어온 단어 하나에 대한 정보를 저장하는 구조체
typedef struct word {
	int search_count;				// 검색 횟수
	char word[SEARCH_WORD_SIZE];	// 단어
} word;

// word의 search_count와 index를 한 쌍으로 저장하는 구조체 (sorting 할 때 사용)
typedef struct search_count_indexs {
	int search_count;
	int index;
} sc_i;

//* thread 생성 시 넘길 인자들에 대한 구조체
typedef struct thread_arg {
	int clnt_sock;				// 소켓 디스크립터
	int word_cnt;				// 총 단어 개수
	word* words;				// 단어 배열 주소
} thread_arg;

//! 메인 함수
int main(int argc, char* argv[]) {
	if (argc != 2) {
		fprintf(stderr, "Usage : %s <Port>\n", argv[0]);
		exit(1);
	}

	//* 검색어와 검색 횟수에 대한 정보를 읽어오기 (data.txt)
	// 읽어온 검색어에 대한 정보 저장할 배열 선언
	word word_list[WORD_CNT_MAX];

	// 파일 열기
	FILE* fp;
	fp = fopen(FILE_NAME, "r");
	if (fp == NULL) {
		error_handling("fopen() error");
	}

	// fgets()로 한 줄씩 반복해서 읽어오기 (fgets()가 NULL 반환하거나 단어 개수가 WORD_CNT_MAX에 도달하면 종료)
	char line[SEARCH_WORD_SIZE];	// 읽어들인 한 줄 저장할 배열
	int word_cnt = 0;	// 읽어온 단어 개수 저장
	while ((fgets(line, sizeof(line), fp) != NULL) && (word_cnt < WORD_CNT_MAX)) {
		// strtok()로 "|" 기준으로 "단어|검색횟수" 파싱, 각각 저장하기
		// 단어 저장
		char* ptr = strtok(line, "|");
		if (ptr == NULL) continue;
		strcpy(word_list[word_cnt].word, ptr);

		// 검색 횟수 저장
		ptr = strtok(NULL, "|");
		if (ptr == NULL) continue;
		word_list[word_cnt].search_count = atoi(ptr);

		word_cnt++;
	}

	// 파일 닫기
	fclose(fp);

	//* 서버측 네트워크 연결 루틴
	int serv_sock;
	int clnt_sock;
	struct sockaddr_in serv_addr;
	struct sockaddr_in clnt_addr;
	socklen_t clnt_addr_size = sizeof(clnt_addr);

	serv_sock = socket(PF_INET, SOCK_STREAM, 0);
	if (serv_sock == -1) {
		error_handling("socket() error");
	}

	memset(&serv_addr, 0, sizeof(serv_addr));
	serv_addr.sin_family = AF_INET;
	serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
	serv_addr.sin_port = htons(atoi(argv[1]));

	if (bind(serv_sock, (struct sockaddr*) &serv_addr, sizeof(serv_addr)) == -1) {
		error_handling("bind() error");
	}

	if (listen(serv_sock, 5) == -1) {
		error_handling("listen() error");
	}

	//* 서버의 메인 스레드에서는 새로운 클라이언트의 접속만 accept() 하는 역할을 수행
	//* 클라이언트의 read/write 작업에 대해서는 각 클라이언트를 담당하는 스레드에서 해결
	while (1) {
		//* 클라이언트 connect() 요청 수락
		clnt_sock = accept(serv_sock, (struct sockaddr*) &clnt_addr, &clnt_addr_size);
		if (clnt_sock == -1) {
			error_handling("accept() error");
		}

		printf(C_GREEN "[CLNT %d] " C_RESET "Connected!\n", clnt_sock);		// 클라이언트 연결 성공 메시지 출력

		//* thread에 넘겨줄 argument 처리
		thread_arg* arg = malloc(sizeof(thread_arg));
		arg->clnt_sock = clnt_sock;	// 소켓 디스크립터 전달
		arg->word_cnt = word_cnt;	// word의 개수 전달
		arg->words = word_list;		// word_list의 시작 주소 전달

		pthread_t tid;
		pthread_create(&tid, NULL, thread_function, arg);
		pthread_detach(tid);		// 클라이언트 측에서 종료하면 자동으로 종료하기


	} //while(1)

	return 0;
}


//* 에러 처리용 함수
void error_handling(char* message) {
	fputs(message, stderr);
	fputc('\n', stderr);
	exit(1);
}


//* thread 내에서 sc_i 구조체 배열 내림차순 정렬할 때 사용할 함수 (qsort()에 사용)
int compare_function(const void* a, const void* b) {
	return ((const sc_i*)b)->search_count - ((const sc_i*)a)->search_count;

	//! a, b의 search_count 차이를 비교
	// if (b - a) < 0 => a > b => a가 b보다 앞에 오도록
	// if (b - a) = 0 => a = b => 순서 유지
	// if (b - a) > 0 => a < b => b가 a보다 앞에 오도록
}


//* 각 client를 담당하는 thread 함수
void* thread_function(void* arg) {
	//* argument 처리
	thread_arg* client_arg = (thread_arg*) arg;
    int sock = client_arg->clnt_sock;
	int word_count = client_arg->word_cnt;
	word* word_list = client_arg->words;
	free(arg);	// argument 처리 다 했으면 바로 메모리 해제해주기

	printf(C_GREEN "[CLNT %d] " C_RESET "thread created!\n", sock);		// 스레드 생성 메시지 출력

	//! 디버깅용 출력 (word_cnt 확인)
	printf(C_RED "[DEBUG] " C_GREEN "[CLNT %d] " C_RESET "word_cnt : %d\n", sock, word_count);

	//! 디버깅용 출력 (word_list 확인)
	for (int i = 0; i < 5; i++) {
		printf(C_RED "[DEBUG] " C_GREEN "[CLNT %d] " C_RESET "word_list[%d] : %s | %d\n", sock, i, word_list[i].word, word_list[i].search_count);
	}

	//* 클라이언트에서 보내는 데이터 처리
	int search_word_len;					// 클라이언트에서 보내는 검색어의 길이 ('\0' 포함한 크기)
	char search_word[SEARCH_WORD_SIZE];	// 클라이언트에서 보내는 검색어 저장할 버퍼
	int read_len;							// read로 읽어온 길이

	while(1) {
		//* 클라이언트에서 실시간으로 전송되는 데이터 수신받기
		// 문자열 길이 수신받기
		read_len = read(sock, &search_word_len, sizeof(int));
		if (read_len == -1) {
			fprintf(stderr, C_GREEN "[CLNT %d] " C_RESET "read() error : search_word_len\n", sock);
			close(sock);
			return NULL;
		}
		if (read_len == 0) {
			fprintf(stderr, C_GREEN "[CLNT %d] " C_RESET "read() error : client disconnected\n", sock);
			close(sock);
			return NULL;
		}

		//! 디버깅용 출력 (search_word_len 확인)
		printf(C_RED "[DEBUG] " C_GREEN "[CLNT %d] " C_RESET "search_word_len : %d\n", sock, search_word_len);

		// 문자열 수신받기
		read_len = read(sock, search_word, search_word_len);
		if (read_len == -1) {
			fprintf(stderr, C_GREEN "[CLNT %d] " C_RESET "read() error : search_word\n", sock);
			close(sock);
			return NULL;
		}

		//! 디버깅용 출력 (search_word 확인)
		printf(C_RED "[DEBUG] " C_GREEN "[CLNT %d] " C_RESET "search_word : %s\n", sock, search_word);


		//* 클라이언트의 search_word와 word_list의 word들 strstr()로 확인
		// 만약 strstr()이 NULL을 반환하지 않았다면, 해당 word에는 클라이언트가 전송한 search_word를 substring으로 가짐
		sc_i index_list[word_count];		// search_word를 substring으로 가지는 word의 index와, 해당 word의 search_count를 저장할 배열
		int index_count = 0;				// search_word를 substring으로 가지는 word가 몇 개인지 저장하는 변수

		for (int i = 0; i < word_count; i++) {
			if (strstr(word_list[i].word, search_word) != NULL) {
				index_list[index_count].search_count = word_list[i].search_count;
				index_list[index_count].index = i;
				index_count++;
			}
		}
		//! 디버깅용 출력 (index_count 확인)
		printf(C_RED "[DEBUG] " C_GREEN "[CLNT %d] " C_RESET "index_count : %d\n", sock, index_count);

		//* 보낼 단어 개수 전송하기
		int send_word_count = min(10, index_count);		// 만약 index_count가 10보다 작으면 그 개수만큼만 보내면 됨
		write(sock, &send_word_count, sizeof(int));

		// 매칭되는 단어가 있을 때
		if (index_count > 0) {		
			//* word들 search_count 순서로 정렬
			qsort(index_list, index_count, sizeof(sc_i), compare_function);

			//* 보낼 단어 뽑기
			word send_word_list[send_word_count];			// 보낼 단어 개수만큼 word 배열 선언

			for (int i = 0; i < send_word_count; i++) {
				//* 단어 중간에 search_word 포함되는 부분에 색상 넣기

				char* ptr = strstr(word_list[index_list[i].index].word, search_word); // 단어 중간에 search_word 등장하는 위치 찾기
				int prefix = ptr - word_list[index_list[i].index].word; // search_word 등장하기 전 앞부분 길이

				// snprintf()로 문자열 중간에 색상 코드 삽입해서 send_word_list에 입력하기
				snprintf(send_word_list[i].word, SEARCH_WORD_SIZE, 
					"%.*s" C_BLUE "%.*s" C_RESET "%s", 
					prefix, word_list[index_list[i].index].word,	// prefix 길이만큼만 word 출력
					(search_word_len - 1), ptr,						// search_word 길이만큼 ptr(=search_word) 출력
					ptr + (search_word_len - 1)						// 나머지 뒷부분 출력
				);

				send_word_list[i].search_count = index_list[i].search_count;
			}

			//* 단어 리스트 클라이언트에 전송하기
			write(sock, send_word_list, sizeof(word) * send_word_count);

		} // if (index_count > 0)
		// 매칭되는 단어가 없으면 write() 작업 없음
	} // while (1)

	close(sock);
	return NULL;
}