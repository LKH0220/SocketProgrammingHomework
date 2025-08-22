CC = gcc
CFLAGS = -Wall -g
TARGET = game_server
SRCS = MPG_server.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) -pthread
	rm -f $(OBJS)

clean:
	rm -f $(TARGET) $(OBJS)