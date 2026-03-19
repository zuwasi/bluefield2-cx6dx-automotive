# Standalone build for host-based unit testing with GCC 13
CC = gcc-13
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -Werror -g -O0
CFLAGS += -I include -I ../../../drivers/ethernet/cx6
CFLAGS += -DCONFIG_ETH_CX6_DX_TX_RING_SIZE=16
CFLAGS += -DCONFIG_ETH_CX6_DX_RX_RING_SIZE=16
CFLAGS += -DCONFIG_ETH_CX6_DX_CQ_SIZE=32
CFLAGS += -DCONFIG_ETH_CX6_DX_CQ_RING_SIZE=32
CFLAGS += -DCONFIG_ETH_CX6_DX_EQ_SIZE=16
CFLAGS += -DCONFIG_ETH_CX6_DX_EQ_RING_SIZE=16
CFLAGS += -DCONFIG_ETH_CX6_DX_TX_BUF_SIZE=1600
CFLAGS += -DCONFIG_ETH_CX6_DX_RX_BUF_SIZE=1600
CFLAGS += -DCONFIG_ETH_CX6_DX_POLL_BUDGET=32
CFLAGS += -DCONFIG_ETH_CX6_DX_FW_PAGES_MAX=4
CFLAGS += -DCONFIG_ETH_CX6_DX_INIT_TIMEOUT_MS=5000
CFLAGS += -DCONFIG_ETH_CX6_DX_CMD_TIMEOUT_MS=10000
# Coverage flags for Parasoft
COVERAGE_CFLAGS = --coverage -fprofile-arcs -ftest-coverage

DRV_DIR = ../../../drivers/ethernet/cx6

DRV_SRCS = $(DRV_DIR)/cx6_pcie.c \
           $(DRV_DIR)/cx6_device.c \
           $(DRV_DIR)/cx6_queue.c \
           $(DRV_DIR)/cx6_interrupt.c

TEST_SRCS = stubs/cx6_test_stubs.c \
            src/test_cx6_pcie.c \
            src/test_cx6_device.c \
            src/test_cx6_queue.c \
            src/test_cx6_interrupt.c \
            src/test_cx6_eth.c \
            src/test_main.c

SRCS = $(DRV_SRCS) $(TEST_SRCS)

TARGET = cx6_unit_tests

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) -o $@ $^

coverage: $(SRCS)
	$(CC) $(CFLAGS) $(COVERAGE_CFLAGS) -o $(TARGET)_cov $^
	./$(TARGET)_cov
	gcov *.gcda

clean:
	rm -f $(TARGET) $(TARGET)_cov *.gcno *.gcda *.gcov

.PHONY: all coverage clean
