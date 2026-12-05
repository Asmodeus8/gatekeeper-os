UNITY_DIR ?= build/Unity
UNITY := $(UNITY_DIR)/src
SRC := ../../src
CFLAGS := -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -Wconversion -Wno-sign-conversion -O1 -g \
	-fsanitize=address,undefined -fno-sanitize-recover=all -I$(UNITY) -I$(SRC)/wiegand-rx -I$(SRC)/accessd
SRCS := test_main.c test_decode.c test_access.c $(SRC)/accessd/access_core.c $(UNITY)/unity.c

build/unit_tests: $(SRCS) $(SRC)/wiegand-rx/wiegand_decode.h $(SRC)/accessd/access_core.h
	mkdir -p build
	$(CC) $(CFLAGS) $(SRCS) -o $@

$(UNITY)/unity.c:
	git clone -q --depth 1 -b v2.6.1 https://github.com/ThrowTheSwitch/Unity $(UNITY_DIR)

test: build/unit_tests
	./build/unit_tests

clean:
	rm -rf build

.PHONY: test clean
