CC = gcc
CFLAGS = -Wall -Wextra -Werror -Iinclude
LDLIBS = -lncurses
TARGET = sysagenda
SRCS = src/main.c src/event.c src/storage.c src/ipc.c src/ui.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $(TARGET) $(LDLIBS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean