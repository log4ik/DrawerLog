IMAGE ?= drawerlog-build:local

.PHONY: image build clean flash monitor test coverage

image:
	docker build -t $(IMAGE) docker

build: image
	python3 tools/build_id.py
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware all

clean:
	$(MAKE) -C firmware clean

# Wokwi loads the HEX referenced by wokwi.toml; both actions use its UART pane.
flash monitor: build
	@echo 'VS Code: F1 -> Wokwi: Start Simulator. UART: 115200 8N1.'

test coverage: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		sh -c 'python3 tools/check_architecture.py && python3 tools/check_pinout.py && make -C tests $@'
