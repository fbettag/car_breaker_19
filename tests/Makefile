CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c99 -g -O0 -I.. -I./mocks
LDFLAGS = -lm

ifdef SANITIZE
    CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
    LDFLAGS += -fsanitize=address,undefined
endif

ifndef NO_COVERAGE
    ifndef SANITIZE
        CFLAGS += --coverage -fprofile-arcs -ftest-coverage
        LDFLAGS += --coverage
    endif
endif

BUILD_DIR = build
COVERAGE_DIR = coverage

.PHONY: all clean dev-setup test coverage

all: test

dev-setup:
	@command -v gcc >/dev/null 2>&1 || (echo "gcc not found"; exit 1)
	@command -v make >/dev/null 2>&1 || (echo "make not found"; exit 1)

$(BUILD_DIR)/test_car_breaker: test_car_breaker.c mocks/mock_impl.c ../car_breaker_analysis.c ../car_breaker_audit.c
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) test_car_breaker.c mocks/mock_impl.c ../car_breaker_analysis.c ../car_breaker_audit.c -o $@ $(LDFLAGS)

test: $(BUILD_DIR)/test_car_breaker
	./$(BUILD_DIR)/test_car_breaker

coverage: test
	@mkdir -p $(COVERAGE_DIR)
	@if command -v lcov >/dev/null 2>&1; then \
		lcov --capture --directory . --output-file $(COVERAGE_DIR)/coverage.info --include "*/car_breaker_analysis.c" --include "*/car_breaker_audit.c"; \
	fi

clean:
	@rm -rf $(BUILD_DIR) $(COVERAGE_DIR) *.gcda *.gcno *.gcov ../*.gcda ../*.gcno ../*.gcov
