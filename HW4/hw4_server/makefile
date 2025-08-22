CC = gcc
CFLAGS = -Wall -g
TARGET = server
SRCS = hw4_server.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) -pthread
	rm -f $(OBJS)

clean:
	rm -f $(TARGET) $(OBJS)