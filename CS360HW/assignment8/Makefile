CFLAGS = -fsanitize=address -Wall -Wextra -O0 -g -lm

ARGS = 

assignment8: assignment8.o
	cc $(CFLAGS) $^ -o $@

%.o : %.c
	cc $(CFLAGS) -c $< -o $@

run: assignment8
	./assignment8 $(ARGS)

clean:
	rm *.o assignment8






