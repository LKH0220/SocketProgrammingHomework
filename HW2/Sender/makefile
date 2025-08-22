CC = gcc
CFLAGS = -Wall -g
TARGET = hw2_sender
OBJS = hw2_sender.o
SRCS = hw2_sender.c

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(OBJS) : $(SRCS)
	$(CC) -c -o $(OBJS) $(SRCS)

clean:
	rm -f $(TARGET) $(OBJS)