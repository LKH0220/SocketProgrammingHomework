#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/time.h>
#include <pthread.h>
#include <termios.h>
#include "Console.h"

#define MULT_ADDR "239.0.0.1"   // 멀티캐스트 그룹 IP

#define MAX_PANEL_COUNT 100     // 최대 패널 개수
#define MAX_PLAYER_COUNT 8      // 최대 플레이어 수

// 출력 색상 변경
#define C_RESET "\033[0m"
#define C_RED "\033[31m"
#define C_YELLOW "\033[33m"
#define C_BLUE "\033[34m"
#define B_RED "\033[41m"
#define B_BLUE "\033[44m"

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

// 클라이언트에서 서버로 보내는 게임 데이터
typedef struct player_data {
    int player_id;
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

// sending_thread에 넘겨줄 arg 구조체
typedef struct send_arg {
    int send_sock;
    struct sockaddr_in send_addr;
} send_arg;

// 위치 정보를 x, y로 저장하기 위한 구조체
typedef struct xy {
    int x;
    int y;
} xy;

void* receiving_thread(void* arg);
void* sending_thread(void* arg);

xy pos_to_xy (int pos);
int xy_to_pos(xy p_xy);

int main(int argc, char* argv[]) {
    // 현재 터미널 상태를 저장
    struct termios orig;
    tcgetattr(STDIN_FILENO, &orig);

    if (argc != 3) {
        fprintf(stderr, "Usage : %s <IP> <Port>\n", argv[0]);
        exit(1);
    }

    //* 네트워크 설정
    int sock;
    struct sockaddr_in serv_addr, from_addr;
    // serv_addr은 클라이언트가 서버로 보낼 때 쓸 주소 구조체
    // from_addr은 서버가 보낸 주소를 저장할 주소 구조체
    socklen_t addr_size = sizeof(serv_addr);

    sock = socket(PF_INET, SOCK_DGRAM, 0);
    if (sock == -1) {
        perror("socket() error : sock");
        exit(1);
    }

    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = inet_addr(argv[1]);
    serv_addr.sin_port = htons(atoi(argv[2]));

    //! 멀티캐스트 설정
    int mult_sock;
    struct sockaddr_in mult_addr;
    int recv_port = atoi(argv[2]) + 1;  // 서버측의 send_port

    mult_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (mult_sock == -1) {
        perror("socket() error : mult_sock");
        exit(1);
    }

    memset(&mult_addr, 0, sizeof(mult_addr));
    mult_addr.sin_family = AF_INET;
    mult_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    mult_addr.sin_port = htons(recv_port);

    // 동일한 UDP 포트에 여러 소켓을 bind 하기 위한 처리
    int reuse = 1;
    setsockopt(mult_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(int));

    // 멀티캐스트 수신용 소켓을 mult_addr에 바인딩
    if (bind(mult_sock, (struct sockaddr*) &mult_addr, sizeof(mult_addr)) == -1) {
        perror("bind() error : mult_sock");
        exit(1);
    }

    // 멀티캐스트 그룹에 가입
    struct ip_mreq join_addr;
    join_addr.imr_multiaddr.s_addr = inet_addr(MULT_ADDR);
    join_addr.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(mult_sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, (void*) &join_addr, sizeof(join_addr));


    //* 서버에 접속 요청 보내기
    char* message = "접속 요청";
    sendto(sock, message, strlen(message), 0, (struct sockaddr*) &serv_addr, addr_size);
    printf(C_BLUE "[CLNT]" C_RESET " 서버에 접속 요청 전송\n");

    //* 서버에서 보내는 game_set 받기
    int recv_flag = -1;
    while (recv_flag == -1) {
        int recv_len = recvfrom(sock, &game_set, sizeof(game_set), 0, (struct sockaddr*) &from_addr, &addr_size);
        if (recv_len == -1) {
            perror("recvfrom() error : game_set");
            continue;
        }
        
        recv_flag = 1;
    }
    // 데이터 확인
    printf(C_BLUE "[CLNT]" C_RESET " 서버로부터 데이터 전송 받음\n");
    printf("[player_count] : %d\n", game_set.player_count);
    printf("[player_id]    : %d\n", game_set.player_id);
    printf("[grid_size]    : %d\n", game_set.grid_size);
    printf("[game_time]    : %d\n", game_set.game_time);
    printf("[panel_count]  : %d\n", game_set.panel_count);
    printf("[panel_pos]    : ");
    for (int i = 0; i < game_set.panel_count; i++) {
        printf("%d ", game_set.panel_pos[i]);
    }
    printf("\n");
    int ack = game_set.player_id;

    sleep(1);
    sendto(sock, &ack, sizeof(int), 0, (struct sockaddr*) &serv_addr, addr_size);
    
    printf(C_BLUE "[CLNT]" C_RESET " 서버에 ACK(%d)를 보냈습니다.\n", ack);


    char buffer[1024];
    //* 게임 시작 신호 오기 전까지 대기
    while(1) {
        int recv_len = recvfrom(mult_sock, buffer, sizeof(buffer)-1, 0, (struct sockaddr*) &mult_addr, &addr_size);
        buffer[recv_len] = '\0';

        printf("%s\n", buffer);

        if (recv_len > 0) break;
    }

    //* 데이터 수신 스레드와 데이터 송신 스레드를 생성
    // 데이터 송신 스레드는 플레어어의 방향키, 엔터를 입력받을 때 마다 신호를 발생시킴 (p_data)
    pthread_t send_tid;
    send_arg* s_arg = malloc(sizeof(send_arg));
    s_arg->send_sock = sock;
    s_arg->send_addr = serv_addr;
    pthread_create(&send_tid, NULL, sending_thread, s_arg);
    pthread_detach(send_tid);

    // 데이터 수신 스레드는 서버에서 전송하는 데이터를 화면상에 출력하는 역할 (g_data)
    pthread_t recv_tid;
    // recv_thread에 넘겨줘야 하는 데이터 : mult_sock
    pthread_create(&recv_tid, NULL, receiving_thread, &mult_sock);
    pthread_join(recv_tid, NULL);       // 게임 오버 전까지 대기
    

    // 최종 점수 계산
    int red_team_score = 0;
    for (int i = 0; i < game_set.panel_count; i++) {
        if (g_data.grid_data[i] % 2 == 1) red_team_score++;
    }
    int blue_team_score = game_set.panel_count - red_team_score;

    // 승자 결정
    char* winner;
    if (red_team_score > blue_team_score)
        winner = C_RED "RED TEAM WIN" C_RESET;
    else if (red_team_score == blue_team_score)
        winner = C_YELLOW "DRAW" C_RESET;
    else
        winner = C_BLUE "BLUE TEAM WIN" C_RESET;

    sleep(3);
    PrintXY(getWindowWidth()/2 - 3, getWindowHeight()/2 + 2, C_RED "%d" C_RESET " : " C_BLUE "%d", red_team_score, blue_team_score);
    sleep(3);
    PrintXY(getWindowWidth()/2 - (strlen(winner)-7)/2, getWindowHeight()/2 + 4, "%s", winner);
    sleep(5);

    clrscr();
    printf("Game over.\n");

    // 터미널 상태 복구
    tcsetattr(STDIN_FILENO, TCSANOW, &orig);

    return 0;
}

void* receiving_thread(void* arg) {
    //* arg 처리
    int recv_sock = *(int*)arg;
    struct sockaddr_in from_addr;
    socklen_t addr_size = sizeof(from_addr);

    printf(C_BLUE "[Player %d]" C_RESET " 데이터 수신용 스레드 생성됨\n", game_set.player_id);

    //* 터미널 초기 설정
    clrscr();           // 터미널 화면 지우기
    EnableCursor(1);    // 커서 활성화

    // 플레이어 팀 색상 선정
    char* p_team;
    if (game_set.player_id % 2 == 1) p_team = C_RED;   // 홀수면 RED
    else p_team = C_BLUE;                              // 짝수면 BLUE


    while (1) {
        int recv_len = recvfrom(recv_sock, &g_data, sizeof(g_data), 0, (struct sockaddr*) &from_addr, &addr_size);
        if (recv_len == -1) {
            perror("recvfrom() error : g_data");
            continue;
        }

        //! 디버깅용 출력 (g_data 수신 확인)
        //printf(C_RED "[DEBUG]" C_RESET " g_data.left_time : %d\n", g_data.left_time);
        // 나머지 데이터들은 둘 다 배열이라 나중에 확인하자

        //* 전송받은 데이터를 가지고 출력하기
        clrscr();           // 터미널 화면 지우기
        EnableCursor(0);    // 커서 없애기
        int width = getWindowWidth();
        int height = getWindowHeight();

        //* grid 출력하기 (panel, player)
        // 전송받은 판 위치 및 색상 출력하기
        int panel_pos;
        xy panel_xy;
        char* panel_color;

        for (int i = 0; i < game_set.panel_count; i++) {
            panel_pos = game_set.panel_pos[i];      // i번째 패널의 위치 정보 (pos)
            panel_xy = pos_to_xy(panel_pos);

            if (g_data.grid_data[i] % 2 == 1)       // i번째 패널의 count 정보
                panel_color = B_RED;
            else 
                panel_color = B_BLUE;
            
            PrintXY(panel_xy.x, panel_xy.y, "%s " C_RESET, panel_color);
        }

        // 전송받은 플레이어 위치 출력하기
        int o_pos, p_pos;
        xy o_xy, p_xy;
        char* o_team;

        for (int i = 1; i <= game_set.player_count; i++) {
            if (i == game_set.player_id) {
                // 플레이어 위치 정보 저장
                p_pos = g_data.player_pos[i];
                p_xy = pos_to_xy(p_pos);
                continue;  // i가 플레이어 아이디면 잠시 건너뛰기 (마지막에 출력해주기)
            }
            // 플레이어 위치 pos -> xy 변환
            o_pos = g_data.player_pos[i];
            o_xy = pos_to_xy(o_pos);
            // 팀 색상 설정
            if (i % 2 == 1) 
                o_team = C_RED;
            else 
                o_team = C_BLUE;
            PrintXY(o_xy.x, o_xy.y, "%s%d" C_RESET, o_team, i);
        }
        // 클라이언트 플레이어는 가장 마지막에 출력하기
        PrintXY(p_xy.x, p_xy.y, "%s%d" C_RESET, p_team, game_set.player_id);

        //* 맨 밑줄에 UI 출력하기 (현재 플레이어 위치, 남은 시간)
        PrintXY(1, height, "[POS] x:%d  y:%d", p_xy.x, p_xy.y);
        // 게임 시간 출력하기
        PrintXY(width/2, height, "[TIME] %d", g_data.left_time);

        if (g_data.data_flag == 2){
            PrintXY(width/2 - 5, height/2,C_YELLOW "TIME OVER!" C_RESET "\n");
            break;
        }
    }

    return NULL;
}


xy pos_to_xy (int pos) {
    xy ret_xy;
    int zero_based = pos - 1;           // pos를 0을 시작값으로 잠시 변환
    ret_xy.x = zero_based % game_set.grid_size + 1;
    ret_xy.y = zero_based / game_set.grid_size + 1;
    return ret_xy;
}

int xy_to_pos(xy p_xy) {
    int ret_pos;
    ret_pos = p_xy.x + (p_xy.y - 1) * game_set.grid_size;
    return ret_pos;
}


void* sending_thread(void* arg) {
    send_arg* s_arg = (send_arg*) arg;
    int send_sock = s_arg->send_sock;
    struct sockaddr_in send_addr = s_arg->send_addr;
    socklen_t addr_size = sizeof(send_addr);
    free(arg);

    player_data p_data;
    p_data.player_id = game_set.player_id;
    p_data.position = 1;        // 초기 위치 1
    p_data.action_flag = 0;     // 기본 action_flag는 0 (이동)

    int ch;
    xy player_xy = pos_to_xy(p_data.position);  //플레이어의 좌표값을 (x, y) 구조체로 변환한 상태

    while (1) {
        ch = getch();

        // 'A' or 'a'
        if (ch == 'A' || ch == 'a') {
            // x가 1일 경우, x는 더이상 줄어들 수 없음
            if (player_xy.x > 1)
                player_xy.x--;
        }

        // 'D' or 'd'
        if (ch == 'D' || ch == 'd') {
            // x = grid_size일 경우, x는 더이상 늘어날 수 없음
            if (player_xy.x < game_set.grid_size)
                player_xy.x++;
        }

        // 'W' or 'w'
        if (ch == 'W' || ch == 'w') {
            // y = 1일 경우, y는 더이상 줄어들 수 없음
            if (player_xy.y > 1)
                player_xy.y--;
        }

        // 'S' or 's'
        if (ch == 'S' || ch == 's') {
            // y = grid_size일 경우, y는 더이상 늘어날 수 없음
            if (player_xy.y < game_set.grid_size)
                player_xy.y++;
        }

        // Enter
        if (ch == '\n') {
            p_data.action_flag = 1;
        }

        p_data.position = xy_to_pos(player_xy);

        // 클라이언트에 데이터 전송
        sendto(send_sock, &p_data, sizeof(p_data), 0, (struct sockaddr*) &send_addr, addr_size);

        // action_flag 다시 0으로 설정
        p_data.action_flag = 0;
    }

    return NULL;
}