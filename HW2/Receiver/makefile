CC = gcc
CFLAGS = -Wall -g
TARGET = hw2_receiver
OBJS = hw2_receiver.o
SRCS = hw2_receiver.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(OBJS) : $(SRCS)
	$(CC) -c -o $(OBJS) $(SRCS)

clean:
	rm -f $(TARGET) $(OBJS)