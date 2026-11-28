EVIDENCE_DIR ?= build/host-runs
CC = gcc
CFLAGS = -std=c11 -g -O0 -Wall -Wextra -Werror --coverage -I../firmware/App -I../firmware/Devices
SRC = test_drawer.c ../firmware/App/drawer.c ../firmware/Devices/mpu6050.c
.PHONY: test coverage clean
test: build/test_journal_view build/test_drawer build/test_archive build/test_measure_fold build/test_measure_anchor build/test_storage_ring
	./build/test_drawer
	./build/test_archive
	./build/test_measure_fold
	./build/test_measure_anchor
	./build/test_storage_ring
	./build/test_journal_view
	$(MAKE) -C qp_host
	python3 test_qp_product.py $(EVIDENCE_DIR)
	python3 test_sd_cut.py build/cut-runs
	python3 test_host_fault.py build/bus-stuck
build/test_archive: test_archive.c ../firmware/App/archive.c ../firmware/App/drawer.c
	mkdir -p build
	$(CC) $(CFLAGS) $^ -o $@
build/test_drawer: $(SRC) captured_vector.h ../firmware/App/drawer.h ../firmware/Devices/mpu6050.h
	mkdir -p build
	$(CC) $(CFLAGS) $(SRC) -o $@
coverage: test
	gcovr -r .. --filter '../firmware/(App|Devices)/' --txt-metric branch --print-summary --json-summary build/summary.json --html-details build/coverage.html --fail-under-line 95 --fail-under-branch 90
clean:
	rm -rf build

build/test_measure_fold: test_measure_fold.c ../firmware/Platform/measure_fold.h
	mkdir -p build
	$(CC) $(CFLAGS) -I../firmware/Platform test_measure_fold.c -o $@

build/test_measure_anchor: test_measure_anchor.c ../firmware/Platform/measure_anchor.h
	mkdir -p build
	$(CC) $(CFLAGS) -I../firmware/Platform test_measure_anchor.c -o $@

build/test_storage_ring: test_storage_ring.c ../firmware/RTOS/storage_ring.h ../firmware/App/archive.c
	mkdir -p build
	$(CC) $(CFLAGS) -I../firmware/RTOS test_storage_ring.c ../firmware/App/archive.c -o $@

build/test_journal_view: test_journal_view.c ../firmware/QP/journal_view.h ../firmware/App/drawer.c
	mkdir -p build
	$(CC) $(CFLAGS) -I../firmware/QP test_journal_view.c ../firmware/App/drawer.c -o $@
