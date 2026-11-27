CFLAGS = -std=c11 -O2 -fno-omit-frame-pointer -Wall -Wextra -fsanitize=address -g -lm
CC = gcc

ARGS =

tactical-strategy: tactical-strategy.o
	$(CC) $(CFLAGS) $< -o tactical-strategy

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

run: tactical-strategy
	./tactical-strategy $(ARGS)

.PHONY:
clean:
	rm tactical-strategy tactical-strategy.o

