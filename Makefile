IMAGE ?= drawerlog-build:local
RTOS ?= 1
TICK_HZ ?= 1000
BUILD_DIR ?= build-rtos-$(TICK_HZ)
BENCH ?= 0
STACK_CHECK ?= 2
HEAP_BYTES ?= 128

.PHONY: image build clean flash monitor test coverage

image:
	docker build -t $(IMAGE) docker

build: image
	python3 tools/build_id.py
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware all RTOS=$(RTOS) TICK_HZ=$(TICK_HZ) BUILD_DIR=$(BUILD_DIR) BENCH=$(BENCH) STACK_CHECK=$(STACK_CHECK) HEAP_BYTES=$(HEAP_BYTES)

clean:
	$(MAKE) -C firmware clean

# Wokwi loads the HEX referenced by wokwi.toml; both actions use its UART pane.
flash monitor: build
	@echo 'VS Code: F1 -> Wokwi: Start Simulator. UART: 115200 8N1.'

test coverage: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		sh -c 'python3 tools/check_architecture.py && python3 tools/check_pinout.py && make -C tests $@ && python3 tests/test_lab4_collector.py'

.PHONY: build-lab3 build-lab3-comparison
build-lab3: image
	python3 tools/build_baseline.py lab3-original $(IMAGE)

build-lab3-comparison: image
	python3 tools/build_baseline.py lab3-comparison $(IMAGE)
