CC = gcc
CFLAGS = -Wall -g
TARGET = game_client
SRCS = MPG_client.c Console.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) -pthread
	rm -f $(OBJS)

clean:
	rm -f $(TARGET) $(OBJS)