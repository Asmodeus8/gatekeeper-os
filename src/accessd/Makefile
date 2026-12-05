CFLAGS ?= -O2
override CFLAGS += -std=c11 -Wall -Wextra -Werror -D_GNU_SOURCE
LDLIBS += -lgpiod
PREFIX ?= /usr

accessd: main.o access_core.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

install: accessd
	install -D -m 0755 accessd $(DESTDIR)$(PREFIX)/sbin/accessd

clean:
	rm -f accessd *.o

.PHONY: install clean
