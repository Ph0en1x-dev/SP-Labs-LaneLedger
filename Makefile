LAB ?= 5
TICK_HZ ?= 1000
DIAG ?= 0
COMPARE ?= 0
FW_SOURCE ?= lane-qp-v10
EXPERIMENT ?= 0
IMAGE ?= laneledger-stm32c0:lab5

.PHONY: image build clean

image:
	docker build -t $(IMAGE) docker

build: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware all LAB=$(LAB) TICK_HZ=$(TICK_HZ) DIAG=$(DIAG) COMPARE=$(COMPARE) FW_SOURCE=$(FW_SOURCE) EXPERIMENT=$(EXPERIMENT)

clean:
	$(MAKE) -C firmware clean

HOST_CC ?= clang
ifeq ($(shell uname -s),Darwin)
LLVM_PREFIX ?= xcrun
endif
HOST_DIR = firmware/build/host
HOST_SRC = tests/check.c firmware/Devices/lane_sensors.c firmware/App/zones.c
HOST_INC = -Ifirmware/Devices -Ifirmware/App
HOST_FLAGS = -std=c11 -O0 -g -Wall -Wextra -Werror

.PHONY: test coverage check-layers
check-layers:
	python3 tests/check-layers.py
test: check-layers
	mkdir -p $(HOST_DIR)
	$(HOST_CC) $(HOST_FLAGS) $(HOST_INC) $(HOST_SRC) -o $(HOST_DIR)/check
	$(HOST_DIR)/check
	$(HOST_CC) $(HOST_FLAGS) $(HOST_INC) tests/passage_journal.c firmware/App/passage.c firmware/App/journal.c -o $(HOST_DIR)/passage_journal
	$(HOST_DIR)/passage_journal
coverage: check-layers
	mkdir -p $(HOST_DIR)
	clang $(HOST_FLAGS) $(HOST_INC) -fprofile-instr-generate -fcoverage-mapping $(HOST_SRC) -o $(HOST_DIR)/coverage
	LLVM_PROFILE_FILE=$(HOST_DIR)/tests.profraw $(HOST_DIR)/coverage
	$(LLVM_PREFIX) llvm-profdata merge -sparse $(HOST_DIR)/tests.profraw -o $(HOST_DIR)/tests.profdata
	$(LLVM_PREFIX) llvm-cov report $(HOST_DIR)/coverage -instr-profile=$(HOST_DIR)/tests.profdata firmware/Devices/lane_sensors.c firmware/App/zones.c

.PHONY: test-qp
test-qp: test
	$(HOST_CC) $(HOST_FLAGS) $(HOST_INC) tests/qp-lane-path.c firmware/App/passage.c firmware/App/zones.c firmware/Devices/lane_sensors.c -o $(HOST_DIR)/qp-path
	$(HOST_DIR)/qp-path
	python3 tests/check-qp-journal.py
