CC = gcc
CFLAGS = -Wall -g
TARGET = hw1_server
OBJS = hw1_server.o
SRCS = hw1_server.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(OBJS) : $(SRCS)
	$(CC) -c -o $(OBJS) $(SRCS)

clean:
	rm -f $(TARGET) $(OBJS)