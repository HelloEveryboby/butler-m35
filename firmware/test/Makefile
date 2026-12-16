CC      ?= gcc
CFLAGS  := -std=c11 -Wall -Wextra -Werror -O1 -g
SRC     := host_test.c ../main/wav.c ../main/pcm.c ../main/ir_protocol.c \
           ../main/ndef.c ../main/record_guard.c ../main/pairing.c \
           ../main/power_key_logic.c ../main/link_policy.c

host_test: $(SRC) ../main/include/wav.h ../main/include/pcm.h \
           ../main/include/ir_protocol.h ../main/include/ndef.h \
           ../main/include/record_guard.h ../main/include/pairing.h \
           ../main/include/power_key_logic.h ../main/include/link_policy.h
	$(CC) $(CFLAGS) -I../main/include -o $@ $(SRC)

run: host_test
	./host_test

clean:
	rm -f host_test

.PHONY: run clean
