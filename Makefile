CC = gcc
CFLAGS = -Wall -Wextra -Werror -Iinclude
LDLIBS = -lncurses

TARGET = sysagenda
SRCS = src/main.c src/event.c src/storage.c src/ipc.c src/ui.c
OBJS = $(SRCS:.c=.o)

WEB_TARGET = sysagenda-web
WEB_SRCS = src/web_main.c src/event.c src/storage.c src/ipc.c
WEB_OBJS = $(WEB_SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $(TARGET) $(LDLIBS)

web: $(WEB_TARGET)

$(WEB_TARGET): $(WEB_OBJS)
	$(CC) $(WEB_OBJS) -o $(WEB_TARGET)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(WEB_OBJS) $(TARGET) $(WEB_TARGET)

.PHONY: all web clean