CC = gcc
CFLAGS = -std=c11 -g -O0 -Wall -Wextra -Werror --coverage -I../firmware/App -I../firmware/Devices
SRC = test_drawer.c ../firmware/App/drawer.c ../firmware/Devices/mpu6050.c
.PHONY: test coverage clean
test: build/test_drawer
	./build/test_drawer
build/test_drawer: $(SRC) captured_vector.h ../firmware/App/drawer.h ../firmware/Devices/mpu6050.h
	mkdir -p build
	$(CC) $(CFLAGS) $(SRC) -o $@
coverage: test
	gcovr -r .. --filter '../firmware/(App|Devices)/' --txt-metric branch --print-summary --json-summary build/summary.json --html-details build/coverage.html --fail-under-line 95 --fail-under-branch 90
clean:
	rm -rf build
