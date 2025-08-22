CC = gcc
CFLAGS = -Wall -g
TARGET = hw1_client
OBJS = hw1_client.o
SRCS = hw1_client.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(OBJS) : $(SRCS)
	$(CC) -c -o $(OBJS) $(SRCS)

clean:
	rm -f $(TARGET) $(OBJS)