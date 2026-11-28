CC      ?= gcc
CFLAGS  := -std=c11 -Wall -Wextra -Werror -O1 -g
SRC     := host_test.c ../main/wav.c ../main/pcm.c

host_test: $(SRC) ../main/include/wav.h ../main/include/pcm.h
	$(CC) $(CFLAGS) -I../main/include -o $@ $(SRC)

run: host_test
	./host_test

clean:
	rm -f host_test

.PHONY: run clean
