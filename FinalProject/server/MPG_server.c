#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <pthread.h>
#include <time.h>

#define MULT_ADDR "239.0.0.1"
#define TTL 64
#define HZ 60

#define MAX_PANEL_COUNT 100
#define MAX_PLAYER_COUNT 8

// 출력 색상 변경
#define C_RESET "\033[0m"
#define C_RED "\033[31m"
#define C_YELLOW "\033[33m"
#define C_BLUE "\033[34m"

// 게임 초기 설정 등 클라이언트에게 전달할 데이터들을 저장하는 구조체
typedef struct game_init {
    int data_flag;                      // 데이터 종류 판별 플래그
    int player_count;                   // 플레이어 수
    int player_id;                      // 클라이언트가 부여받은 플레이어 번호
    int grid_size;                      // 그리드 크기 (한 변 길이)
    int game_time;                      // 게임 시간
    int panel_count;                    // 패널 총 개수
    int panel_pos[MAX_PANEL_COUNT];     // 패널의 위치 정보를 담은 배열의 포인터
} game_init;

typedef struct send_arg {
    int send_sock;
    struct sockaddr_in mult_addr;
} send_arg;

// 클라이언트에서 서버로 보내는 게임 데이터
typedef struct player_data {
    int player_id;      // 플레이어 id
    int position;       // 플레이어 위치 정보
    int action_flag;    // movement = 0, flip_panel = 1
} player_data;

// 게임 진행 중 반복적으로 전송할 데이터를 정리한 구조체
typedef struct game_data {
    int data_flag;              // 데이터 종류 판별 플래그
    int left_time;              // 남은 게임 시간
    int player_pos[MAX_PLAYER_COUNT + 1];   // 플레이어 위치 (1을 시작으로)
    int grid_data[MAX_PANEL_COUNT];     // 그리드 데이터
} game_data;

game_init game_set;
game_data g_data;

pthread_mutex_t g_data_mutex =  PTHREAD_MUTEX_INITIALIZER;  // g_data에 대해 mutex 설정


void* receiving_thread(void* arg);
void* sending_thread(void* arg);

extern char *optarg;

int main(int argc, char* argv[]) {
    /*
    * argument 처리
    -n : player_count (기본값 2)
    -s : grid_size (기본값 20)
    -b : panel_cnt (기본값 10)
    -t : game_time (기본값 30)
    -p : recv_port (입력 필수)
    */

    game_set.data_flag = 0;     // 처음 게임 설정에 대한 데이터의 flag값은 0으로 설정
    g_data.data_flag = 1;       // 게임 진행 중 전송하는 데이터의 flag값은 1로 설정

    // 기본값 설정
    game_set.player_count = 2;
    game_set.grid_size = 20;
    game_set.panel_count = 10;
    game_set.game_time = 30;
    
    int recv_port = -1;         // 서버의 listen port
    int send_port;              // 서버가 데이터를 전송할 port   

    int opt;
    int arg_error_flag = 0;

    while ((opt = getopt(argc, argv, "n:s:b:t:p:")) != -1) {
        switch (opt) {
            case 'n':       // player_count에 대한 옵션 입력
                game_set.player_count = atoi(optarg);
                printf("플레이어 수 설정됨 : %d\n", game_set.player_count);
                break;

            case 's':
                game_set.grid_size = atoi(optarg);
                printf("게임 그리드 크기 설정됨 : %d\n", game_set.grid_size);
                break;

            case 'b':
                game_set.panel_count = atoi(optarg);
                printf("패널 개수 설정됨 : %d\n", game_set.panel_count);
                break;

            case 't':
                game_set.game_time = atoi(optarg);
                printf("게임 시간 설정됨 : %d\n", game_set.game_time);
                break;

            case 'p':
                recv_port = atoi(optarg);
                printf("포트 설정됨 : %d\n", recv_port);
                break;

            default:        // 지정되지 않은 arg 입력 시
                fprintf(stderr,"[ERROR] 옵션 사용이 잘못되었습니다.\n");
                return 1;
        }
    }
    
    // player_count 유효성 검사
    if (game_set.player_count == 0) {
        fprintf(stderr, "플레이어 수는 0 이상의 짝수만 입력 가능합니다!\n");
            arg_error_flag = 1;
        }
    if (game_set.player_count % 2 != 0) {
        fprintf(stderr, "플레이어 수는 짝수만 입력 가능합니다!\n");
        arg_error_flag = 1;
    }

    // grid_size 유효성 검사
    if (game_set.grid_size < 20 || game_set.grid_size > 100) {
        fprintf(stderr, "게임 그리드의 크기는 20 이상, 100 이하여야 합니다!\n");
        arg_error_flag = 1;
    }

    // panel_count 유효성 검사
    if (game_set.panel_count < 10 || game_set.panel_count > 100 || game_set.panel_count % 2 != 0) {
        fprintf(stderr, "패널의 개수는 10~100 사이의 짝수만 입력 가능합니다!\n");
        arg_error_flag = 1;
    }

    // game_time 유효성 검사
    if (game_set.game_time < 30) {
        fprintf(stderr, "게임 시간은 최소 30초 이상으로 설정해야합니다!\n");
    }

    // 포트 번호 입력 여부 확인
    if (recv_port == -1) {
        fprintf(stderr, "-p [포트 번호] 입력은 필수입니다!\n");
        return 1;
    }

    // 옵션 오입력 시 처리
    if (arg_error_flag == 1) {
        fprintf(stderr, "옵션을 다시 입력해주세요!\n");
        return 1;
    }

    // arg 확인
    printf("모든 옵션이 올바르게 설정되었습니다.\n");
    printf("[player_count] : %d\n", game_set.player_count);
    printf("[grid_size]    : %d\n", game_set.grid_size);
    printf("[panel_count]  : %d\n", game_set.panel_count);
    printf("[game_time]    : %d\n", game_set.game_time);
    printf("[recv_port]    : %d\n", recv_port);

    send_port = recv_port + 1;  // 전송용 포트 번호를 recv_port의 +1로 설정 (클라이언트에서는 반대로 수신용 포트 번호가 +1)

    int grid_area = game_set.grid_size*game_set.grid_size;  // 그리드 칸 개수
    
    // 랜덤 패널 위치 생성
    int count = 0;  // 확정된 랜덤 숫자의 개수
    srand((unsigned)time(NULL));                // 시간을 seed값으로 설정
    
    printf("랜덤 생성된 패널 위치 : ");
    while(count < game_set.panel_count) {
        int i;
        // 1 ~ (그리드 칸 수) 사이의 랜덤 숫자 하나 생성
        int value = rand() % grid_area + 1;

        // 중복 검사
        for (i = 0; i < count; i++) {
            if (game_set.panel_pos[i] == value) {
                break;
            }
        }

        // 만약 for 문에서 탈출한 순간 count와 i가 같으면 중복 없음
        if (count == i) {
            game_set.panel_pos[i] = value;
            printf("%d ", value);
            count++;
        }
    }
    printf("\n");

    for (int i = 0; i < game_set.panel_count/2; i++) {
        g_data.grid_data[i]++;
    }

    //! 이 시점에 game_set에서 player_id를 제외한 나머지 데이터는 전부 채워짐

    //* 네트워크 설정
    int send_sock, recv_sock;
    struct sockaddr_in mult_addr, serv_addr, from_addr;
    socklen_t addr_size = sizeof(from_addr);
    int time_live = TTL;

    // 송신용 소켓 설정 (멀티캐스트)
    send_sock = socket(PF_INET, SOCK_DGRAM, 0);
    if (send_sock == -1) {
        perror("socket() error : send_sock");
        exit(1);
    }

    // 멀티캐스트용 주소 mult_addr 설정
    memset(&mult_addr, 0, sizeof(mult_addr));
    mult_addr.sin_family = AF_INET;
    mult_addr.sin_addr.s_addr = inet_addr(MULT_ADDR);
    mult_addr.sin_port = htons(send_port);

    setsockopt(send_sock, IPPROTO_IP, IP_MULTICAST_TTL, (void*) &time_live, sizeof(time_live));

    // 수신용 소켓 설정
    recv_sock = socket(PF_INET, SOCK_DGRAM, 0);
    if (recv_sock == -1) {
        perror("socket() error : recv_sock");
        exit(1);
    }

    // serv_addr 설정
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    serv_addr.sin_port = htons(recv_port);

    if (bind(recv_sock, (struct sockaddr*) &serv_addr, sizeof(serv_addr)) == -1) {
        perror("bind() error");
        exit(1);
    }

    //* 클라이언트 접속 처리 (game_set 전송, listen thread 생성 등)
    int cur_player_count = 0;                           // 현재 접속한 플레이어 수
    char buffer[1024];

    printf(C_RED "[Server]" C_RESET " 새로운 클라이언트의 요청을 기다리는 중입니다...\n");

    while (cur_player_count < game_set.player_count) {
        //! 먼저 클라이언트에서 접속 메시지를 전송
        int recv_len = recvfrom(recv_sock, buffer, sizeof(buffer)-1, 0, (struct sockaddr*) &from_addr, &addr_size);
        if (recv_len == -1) {
            perror("recvfrom() error : client connection");
            continue;
        }
        buffer[recv_len] = '\0';    // 버퍼에 널문자 확실하게 넣기

        // 새 클라이언트 접속 메시지 출력 (IP:Port)
        printf(C_RED "[Server]" C_RESET " 새로운 플레이어 [%s:%d] 접속 : %s\n", inet_ntoa(from_addr.sin_addr), ntohs(from_addr.sin_port), buffer);

        // 클라이언트 플레이어 아이디 갱신
        int client_player_id = cur_player_count + 1;    // cur_player_count는 0부터 시작, player_id는 1부터 부여 -> +1 해서 넣어주기
        game_set.player_id = client_player_id;

        // 접속한 클라이언트에 game_set 전송하기 (ack 전달받고 제대로 받았을 때 까지 확인)
        int ack = -1;
        while (ack != client_player_id) {   // ack로 해당 클라이언트에 부여한 player_id가 수신될 때 까지 보내기 (reliable UDP)
            //! 클라이언트에게 game_set 데이터 전송 (클라이언트 측은 이 데이터를 보고 ack로 game_set.player_id를 echo)
            sendto(send_sock, &game_set, sizeof(game_set), 0, (struct sockaddr*) &from_addr, addr_size);
            printf(C_RED "[Server] " C_RESET "Player %d 에게 game_set 데이터 전송 완료\n",client_player_id);

            //! 클라이언트에서 ack 수신받기
            printf("클라이언트로부터 Ack 수신 대기중\n");
            recv_len = recvfrom(recv_sock, &ack, sizeof(int), 0, (struct sockaddr*) &from_addr, &addr_size);
            if (recv_len == -1) {
                perror("recvfrom() error : ack");
            }
            printf(C_BLUE "[Player %d]" C_RESET " ACK : %d\n", client_player_id, ack);
        }
        
        // 현재 접속한 플레이어 수 +1
        cur_player_count++;

        if (cur_player_count == game_set.player_count) {
            printf(C_RED "[Server]" C_RESET " 모든 플레이어가 접속했습니다.\n");
            sleep(3);   // 딜레이
            printf(C_RED "[Server]" C_RESET " 잠시 뒤 게임이 시작됩니다.\n");

             // 멀티캐스트로 안내 메시지를 클라이언트들에게 보내기
            char* message = C_RED "[Server]" C_RESET " 잠시 뒤 게임이 시작됩니다.";
            sendto(send_sock, message, strlen(message), 0, (struct sockaddr*)&mult_addr, sizeof(mult_addr));
        }
    }

    //* 각 클라이언트에서 보내는 데이터를 수신할 스레드 생성
    sleep(3);   // 딜레이
    pthread_t recv_tid;

    pthread_create(&recv_tid, NULL, receiving_thread, &recv_sock);
    pthread_detach(recv_tid);

    //* 클라이언트에게 게임 데이터를 전송할 스레드 생성
    pthread_t send_tid;
    send_arg* s_arg = malloc(sizeof(send_arg));
    s_arg->send_sock = send_sock;
    s_arg->mult_addr = mult_addr;

    pthread_create(&send_tid, NULL, sending_thread, s_arg);
    pthread_join(send_tid, NULL);
    // sending_thread 끝나면 프로그램 종료되도록


    printf(C_RED "[Server]" C_RESET " 게임 종료!\n");
    sleep(3);
    printf(C_RED "[Server]" C_RESET " 서버를 종료합니다.!\n");
    sleep(3);
    return 0;
}


//* 클라이언트 측에서 보내는 데이터를 수신하는 함수
void* receiving_thread(void* arg) {
    //* arg 처리
    int recv_sock = *(int*)arg;
    struct sockaddr_in from_addr;                       // recvfrom 으로 전송받을 클라이언트의 주소 정보를 임시로 저장할 공간
    socklen_t addr_size = sizeof(from_addr);

    printf(C_RED "[Server]" C_RESET " 데이터 수신용 스레드 생성됨\n");

    player_data p_data; // 클라이언트가 전송하는 데이터를 저장할 버퍼

    //* 클라이언트에서 보내는 데이터 수신
    while (1) {
        int recv_len = recvfrom(recv_sock, &p_data, sizeof(p_data), 0, (struct sockaddr*) &from_addr, &addr_size);
        if (recv_len == -1) {
            perror("recvfrom() error");
            continue;
        }

        //* 플레이어가 보낸 데이터 처리
        // movement event
        if (p_data.action_flag == 0) {
            pthread_mutex_lock(&g_data_mutex);
            g_data.player_pos[p_data.player_id] = p_data.position;
            pthread_mutex_unlock(&g_data_mutex);

            printf(C_BLUE "[Player %d]" C_RESET " POS : %d \n", p_data.player_id, p_data.position);
        }
        
        // flip panel event
        if (p_data.action_flag == 1) {
            int flip_position = p_data.position;
            pthread_mutex_lock(&g_data_mutex);
            for (int i = 0; i < game_set.panel_count; i++) {
                // flip한 위치에 panel이 있는지 확인
                if (game_set.panel_pos[i] == flip_position) {
                    // 해당 위치에 panel이 있으면 grid_dat에 +1 하고 break;
                    g_data.grid_data[i]++;
                    printf(C_BLUE "[Player %d]" C_RESET " Fliped : %d (%d) \n", p_data.player_id, p_data.position, g_data.grid_data[i]);
                    break;
                }
            }
            pthread_mutex_unlock(&g_data_mutex);
        }
    } // while (1)

    return NULL;
}

//* 현재 진행 중인 게임의 데이터를 클라이언트에게 반복 전송하는 스레드 함수
void* sending_thread(void* arg) {
    //* arg 처리
    send_arg* s_arg = (send_arg*) arg;
    int send_sock = s_arg->send_sock;
    struct sockaddr_in send_addr = s_arg->mult_addr;
    socklen_t addr_size = sizeof(send_addr);
    free(arg);

    time_t start_time, cur_time;
    start_time = time(NULL);
    int temp_time;

    while (1) {
        // 타이머 체크 및 시간 제한 기능
        cur_time = time(NULL);
        int left_time = game_set.game_time - (int)(cur_time - start_time);
        if (left_time < 0) break;

        if (temp_time != cur_time){
            printf(C_RED "[Server]" C_RESET " 남은 시간 : %d\n", left_time);
        }

        pthread_mutex_lock(&g_data_mutex);
        g_data.left_time = left_time;
        sendto(send_sock, &g_data, sizeof(g_data), 0, (struct sockaddr*)&send_addr, addr_size);
        pthread_mutex_unlock(&g_data_mutex);

        temp_time = cur_time;

        usleep(1000000/HZ);  // 서버 틱 레이트 설정 (1초에 몇 번 데이터 전송을 할지)
    }

    g_data.data_flag = 2;    // 게임 종료 시 flag 2로 알리기

    sendto(send_sock, &g_data, sizeof(g_data), 0, (struct sockaddr*)&send_addr, addr_size);

    return NULL;
}
