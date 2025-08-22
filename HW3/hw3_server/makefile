CC = gcc
CFLAGS = -Wall -g -pthread
TARGET = hw3_server
OBJS = hw3_server.o
SRCS = hw3_server.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(OBJS) : $(SRCS)
	$(CC) -c -o $(OBJS) $(SRCS)

clean:
	rm -f $(TARGET) $(OBJS)