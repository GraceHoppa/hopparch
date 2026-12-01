# hoppix: the game is one file; this only adds the warnings, tests and GIFs.
#   make          build ./hoppix
#   make test     unit tests under AddressSanitizer + UBSan
#   make gif      re-record the GIFs in docs/ (needs ffmpeg)
CC      ?= cc
CFLAGS  ?= -O2
WARN    := -std=c11 -Wall -Wextra -Wpedantic -Werror

hoppix: hoppix.c
	$(CC) $(WARN) $(CFLAGS) -o $@ hoppix.c

test: hoppix.c tools/test.c
	mkdir -p build
	$(CC) $(WARN) -Wno-unused-function -O1 -g -fsanitize=address,undefined \
		-fno-sanitize-recover=all -o build/test tools/test.c
	./build/test

gif: hoppix
	sh tools/gifs.sh

clean:
	rm -rf hoppix build

.PHONY: test gif clean
