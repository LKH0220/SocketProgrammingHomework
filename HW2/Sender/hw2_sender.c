#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>   // 시간 측정

#define BUFFER_SIZE 4096
#define TIMEOUT (500 * 1000)        // 500 * 1000 마이크로초 = 500 밀리초
#define FILE_NAME "test_pdf.pdf"

typedef struct {
    unsigned int seq;               // 4 Bytes
    unsigned int data_byte;         // 4 Bytes
    char data[BUFFER_SIZE];         // 4096 Bytes
} pkt;

void error_handling(char* message) {
    fputs(message, stderr);
    fputc('\n', stderr);
    exit(1);
}

int main(int argc, char* argv[]) {

    if (argc != 2) {
        printf("Usage : %s <port>\n", argv[0]);
        exit(1);
    }

    int server_socket;
    
    // socket()
    server_socket = socket(PF_INET, SOCK_DGRAM, 0); // IPv4, UDP 사용
    if (server_socket == -1) {
        error_handling("socket() error");
    }

    struct sockaddr_in server_address, client_address;
    socklen_t client_address_size = sizeof(client_address);

    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = htonl(INADDR_ANY);
    server_address.sin_port = htons(atoi(argv[1]));

    if (bind(server_socket, (struct sockaddr*) &server_address, sizeof(server_address)) == -1) {
        error_handling("bind() error");
    }

    // 클라이언트 대기
    printf("클라이언트 대기중...\n");

    int recv_len;
    int ACK = -1;               // 클라이언트의 연결 및 ACK를 확인하기 위한 변수

    recv_len = recvfrom(
        server_socket,
        &ACK,
        sizeof(int),
        0,
        (struct sockaddr*) &client_address,
        &client_address_size
    );
    // 클라이언트로부터 int 하나 전달받아서 연결 상태 확인
    // 연결 시 0을 전달, 데이터에 대한 ACK는 seq 번호를 전달

    // timeout 설정하기
    struct timeval timeout = {0, TIMEOUT};      // timeout 시간 설정
    int timeout_len = sizeof(timeout);          // timeout의 사이즈 저장
    setsockopt(server_socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, timeout_len);  // SO_RCVTIMEO -> TIMEOUT 마이크로초 로 설정

    // 데이터를 보내기 위한 패킷 설정
    pkt packet;     // 패킷 구조체 생성
    memset(&packet, 0, sizeof(pkt));     // 구조체 내용 초기화

    // 보내려는 파일 열기
    FILE* fp = fopen(FILE_NAME, "rb");
    if (fp == NULL) {
        error_handling("fopen() error");
    }

    // 파일 사이즈 측정
    unsigned long file_size;
    fseek(fp, 0, SEEK_END);
    file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    // 파일 사이즈 전송하기
    sendto(
        server_socket,
        &file_size,
        sizeof(unsigned long),
        0,
        (struct sockaddr*) &client_address,
        client_address_size                     // sendto의 마지막 인자는 주소  
    );
    printf("파일 크기 전송 완료 : %ld bytes\n", file_size);

    // 개선 : 파일 사이즈도 loss 날 수 있으니, ACK 받아서 보내졌는지 확인하고, ACK 안오면 다시 보내는게 좋아보임

    // 데이터를 다 보낼 때 까지 반복
    unsigned long total_sent_byte = 0;       // 총 보낸 데이터 크기
    unsigned long cur_sent_byte;             // 현재 seq에서 보낸 데이터 크기
    unsigned int seq_num = 0;                // seq 번호

    // 시간 측정 시작
    struct timeval time;
    double start_ms, end_ms;

    gettimeofday(&time, NULL);
    start_ms = time.tv_sec * 1000 + time.tv_usec / 1000; //밀리초 = 초 * 1000 + 마이크로초 / 1000 

    while (file_size > total_sent_byte) {

        // 데이터를 일정 분량 자르기 (BUFFER_SIZE 만큼 읽어오기)
        cur_sent_byte = fread(packet.data, 1, BUFFER_SIZE, fp);

        // 데이터 패킷에 seq 번호 부여 
        seq_num++;                  //seq는 1부터 시작
        packet.seq = seq_num;

        // 데이터 패킷에 데이터 사이즈 기입
        packet.data_byte = cur_sent_byte;
        
        // ACK 받을 때 까지 반복
        while (1) {
            // 데이터 전송 sendto()
            sendto(
                server_socket,
                &packet,
                sizeof(unsigned int) * 2 + packet.data_byte,
                0,
                (struct sockaddr*) &client_address,
                client_address_size
            );

            // recvfrom() 대기 (timeout 설정만큼 기다림)
            recv_len = recvfrom(
                server_socket,
                &ACK,
                sizeof(int),
                0,
                (struct sockaddr*) &client_address,
                &client_address_size
            );
            
            // 성공 시 다음 데이터 전송
            // 성공 조건은 recvfrom의 정상 작동, 받은 ACK가 방금 보낸 packet의 seq와 동일해야 함
            if (recv_len > 0 && ACK == seq_num) {
                printf("Packet (seq : %d) 전송 성공\n", seq_num);
                break;
            }
            // 실패 시 재전송 시도 (반복문 처음으로 돌아가기)
            else {
                printf("Packet (seq : %d) 전송 실패\n", seq_num);
                printf("재전송 시도합니다.\n");
                continue;
            }
        }

        total_sent_byte += cur_sent_byte;
    }

    // 시간 측정 종료
    gettimeofday(&time, NULL);
    end_ms = time.tv_sec * 1000 + time.tv_usec / 1000;

    double ms = end_ms - start_ms;
    double throughput = ((double) file_size) / (ms / 1000); // 데이터 크기 / 전송 시간 (초)

    printf("Throughput : %.2lf B/s (%lu Bytes / %.2lf sec)\n", throughput, file_size, ms/1000);

    fclose(fp);
    close(server_socket);

    return 0;
}