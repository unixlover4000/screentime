CC = gcc
CFLAGS += -Wall $(shell pkg-config --cflags gtk+-3.0 gio-unix-2.0)
LDLIBS += $(shell pkg-config --libs gtk+-3.0 gio-unix-2.0)
PREFIX = /usr
SOURCES = screentime.c store.c tracker.c category.c

all: screentime

screentime: $(SOURCES) store.h tracker.h category.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

install: screentime
	install -Dm755 screentime $(DESTDIR)$(PREFIX)/bin/screentime
	install -Dm644 screentime.desktop $(DESTDIR)$(PREFIX)/share/applications/screentime.desktop

clean:
	rm -f screentime

.PHONY: all install clean
