CC = gcc
CFLAGS = -Wall -g
TARGET = hw3_client
OBJS = hw3_client.o
SRCS = hw3_client.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(OBJS) : $(SRCS)
	$(CC) -c -o $(OBJS) $(SRCS)

clean:
	rm -f $(TARGET) $(OBJS)