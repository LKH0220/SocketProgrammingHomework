CC = gcc
CFLAGS = -Wall -g
TARGET = client
SRCS = hw4_client.c Console.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) -pthread
	rm -f $(OBJS)

clean:
	rm -f $(TARGET) $(OBJS)