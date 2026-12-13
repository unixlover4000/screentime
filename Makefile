CC = gcc
CFLAGS += -Wall $(shell pkg-config --cflags gtk+-3.0 gio-unix-2.0)
LDLIBS += $(shell pkg-config --libs gtk+-3.0 gio-unix-2.0)
PREFIX = /usr
SOURCES = task_heatmap.c store.c tracker.c category.c

all: task-heatmap

task-heatmap: $(SOURCES) store.h tracker.h category.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

install: task-heatmap
	install -Dm755 task-heatmap $(DESTDIR)$(PREFIX)/bin/task-heatmap
	install -Dm644 task-heatmap.desktop $(DESTDIR)$(PREFIX)/share/applications/task-heatmap.desktop

clean:
	rm -f task-heatmap

.PHONY: all install clean
