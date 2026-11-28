IMAGE ?= drawerlog-build:local
TICK_HZ ?= 1000
RUN = docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(IMAGE)
.PHONY: build test
build:
	python3 tools/build_id.py
	$(RUN) make -j4 -C firmware RTOS=1 TICK_HZ=$(TICK_HZ) BUILD_DIR=build-qp-current-$(TICK_HZ)
test:
	$(RUN) make -B -C tests test

.PHONY: lab3-original lab3-comparison lab4
lab3-original lab3-comparison lab4:
	python3 tools/build_baseline.py $@ $(IMAGE)

.PHONY: image coverage
image:
	docker build -t $(IMAGE) docker

coverage:
	$(RUN) make -C tests coverage
