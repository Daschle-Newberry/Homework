
CFLAGS = -fsanitize=address -Wall -Wextra -O0 -g -lm

SRCDIR = src
BUILDDIR = build


all: $(BUILDDIR) $(BUILDDIR)/myftpserve $(BUILDDIR)/myftp

$(BUILDDIR):
	mkdir $(BUILDDIR)

$(BUILDDIR)/myftp: $(BUILDDIR)/myftp.o
	cc $(CFLAGS) $^ -o $@

$(BUILDDIR)/myftpserve: $(BUILDDIR)/myftpserve.o
	cc $(CFLAGS) $^ -o $@

$(BUILDDIR)/%.o : $(SRCDIR)/%.c
	cc $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILDDIR)






