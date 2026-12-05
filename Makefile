CC = gcc
CFLAGS = -O2 -Wall -Wextra -std=c11
sdforge: sdforge.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<
test: sdforge
	./sdforge --selftest
	sh tests/smoke.sh
clean:
	rm -f sdforge
