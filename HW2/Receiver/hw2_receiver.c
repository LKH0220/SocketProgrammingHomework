#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define BUFFER_SIZE 4096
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
    int sock;
    struct sockaddr_in server_address, from_address;
    socklen_t from_address_size = sizeof(from_address);

    if (argc != 3) {
        printf("Usage : %s <IP> <port>\n", argv[0]);
        exit(1);
    }

    sock = socket(PF_INET, SOCK_DGRAM, 0);
    if (sock == -1) {
        error_handling("socket() error");
    }

    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = inet_addr(argv[1]);
    server_address.sin_port = htons(atoi(argv[2]));

    int ACK = 0;
    int recv_len;

    // 서버에게 접속 알리기
    sendto(
        sock,                                   // 데이터 전송에 사용될 UDP 소켓의 파일 디스크립터
        &ACK,                                   // 전송할 데이터를 저장하고 있는 버퍼의 "주소 값"
        sizeof(int),                            // 전송할 데이터 크기 (Byte 단위)
        0,                                      // flag값 (옵션 지정을 위해, 따로 옵션 없으면 0)
        (struct sockaddr*) &server_address,     // 목적지 주소 정보를 담고 있는 sockaddr 구조체 변수의 "주소 값"
        sizeof(server_address)                  // 앞의 목적지 주소 정보 구조체 변수의 크기
    );

    //! 서버는 클라이언트 접속 전달 받고 파일 사이즈 보내기

    // 파일 사이즈 받아서 저장
    unsigned long file_size;
    recv_len = recvfrom(                
        sock,                                   // 데이터 수신에 사용될 UDP 소켓의 파일 디스크립터
        &file_size,                             // 데이터 수신에 사용될 버퍼의 "주소 값"
        sizeof(unsigned long),                  // 수신할 "최대" 바이트 수 (버퍼의 크기를 넘을 수 없음)
        0,                                      // 옵션 지정을 위한 매개변수, 지정할 옵션 없으면 0
        (struct sockaddr*) &from_address,       // 발신지 주소 정보를 채워 넣을 sockaddr 구조체 변수의 "주소 값"
        &from_address_size                      // 전달된 주소에 해당하는 구조체 변수의 크기 정보를 담은 변수의 "주소 값"
    );

    // 개선 : 파일 사이즈가 loss 날 수 있으니 여기도 ACK를 보내서 혹시라도 못받을 경우 서버가 재전송 할 수 있도록 하는게 좋을 듯

    printf("파일 크기 : %ld bytes\n", file_size);

    FILE* fp = fopen(FILE_NAME, "wb");
    if (fp == NULL) {
        error_handling("fopen() error");
    }

    unsigned long total_recieved_byte = 0;
    unsigned long cur_received_byte;
    pkt packet;
    int cur_seq = 1; // seq 1부터 시작

    while (file_size > total_recieved_byte) {
        // 파일 데이터 받기
        recv_len = recvfrom(
            sock,
            &packet,
            sizeof(pkt),
            0,
            (struct sockaddr*) &from_address,
            &from_address_size
        );

        // 받은 패킷의 seq 그대로 재전송
        sendto(
                sock,
                &packet.seq,
                sizeof(int),
                0,
                (struct sockaddr*) &server_address,
                sizeof(server_address)
            );

        // 파일 데이터가 원하는 데이터인지 확인 (packet의 seq가 cur_seq와 동일해야함)
        // 틀릴 경우 
        if (packet.seq != cur_seq) {
            printf("잘못된 패킷 (seq : %d)\n", packet.seq);
        }
        // 맞을 경우 fwrite
        else {
            printf("패킷 전송받음 (seq : %d | %d Bytes)\n", packet.seq, recv_len);
            fwrite(packet.data, 1, packet.data_byte, fp);
            cur_seq++;
            total_recieved_byte += packet.data_byte;
        }
    }

    printf("전송 완료, 데이터 크기 : %ld byets\n", total_recieved_byte);

    fclose(fp);
    close(sock);
    
    return 0;
}