IMAGE ?= drawerlog-build:local

.PHONY: image build clean flash monitor

image:
	docker build -t $(IMAGE) docker

build: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware all

clean:
	$(MAKE) -C firmware clean

# Wokwi loads the HEX referenced by wokwi.toml; both actions use its UART pane.
flash monitor: build
	@echo 'VS Code: F1 -> Wokwi: Start Simulator. UART: 115200 8N1.'
