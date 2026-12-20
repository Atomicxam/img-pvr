CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Werror

pvrprobe: pvrprobe.c
	$(CC) $(CFLAGS) -static -o $@ $<

clean:
	rm -f pvrprobe
