ROOT := $(CURDIR)
QUICKSAFE_DEMO ?= ../..
QUICKSAFE_BUILD ?= $(QUICKSAFE_DEMO)/build
GLIBC_BUILD ?= /home/jdlu.guest/huawei2026/quickSafe_mte/build
BUILD := $(ROOT)/build
LOG_DIR := $(ROOT)/logs
CONFIG_DIR := $(ROOT)/config
SRC_DIR := $(ROOT)/src
RUN_DIR := $(BUILD)/run

LLVM_BINDIR ?=
CC := $(if $(LLVM_BINDIR),$(LLVM_BINDIR)/clang,clang)
PYTHON ?= python3
CFLAGS ?= -g -O0 -Wall -Wextra -Wpedantic
ASAN_FLAGS ?= -fsanitize=address -fno-omit-frame-pointer
PORT ?= 0
HOST ?= 127.0.0.1
TS := $(shell date +%Y%m%d_%H%M%S)

PASS_SO := $(QUICKSAFE_BUILD)/QuickSafePass.so
MTE_PASS_SO := $(QUICKSAFE_BUILD)/QuickSafeMtePass.so
RUNTIME_LIB := $(QUICKSAFE_BUILD)/libqs_runtime.a
GLIBC_LD := $(GLIBC_BUILD)/elf/ld-linux-aarch64.so.1
GLIBC_LIBPATH := $(GLIBC_BUILD):$(GLIBC_BUILD)/nptl:$(GLIBC_BUILD)/math:$(GLIBC_BUILD)/dlfcn:$(GLIBC_BUILD)/rt

VULN_SRC := $(SRC_DIR)/vulnerable_server.c
HEAP_LINE := $(shell awk '/QS_TARGET_HEAP_ALLOC/{ print NR; exit }' $(VULN_SRC) 2>/dev/null)
STACK_LINE := $(shell awk '/QS_TARGET_STACK_BUFFER/{ print NR; exit }' $(VULN_SRC) 2>/dev/null)

ORIGINAL_BIN := $(BUILD)/vulnerable_server.original
ASAN_BIN := $(BUILD)/vulnerable_server.asan
GUARD_BIN := $(BUILD)/vulnerable_server.guard
GUARD_ASAN_BIN := $(BUILD)/vulnerable_server.guard_asan
MTE_BIN := $(BUILD)/vulnerable_server.mte
MTE_ASAN_BIN := $(BUILD)/vulnerable_server.mte_asan

GUARD_CONFIG := $(CONFIG_DIR)/guard_page_targets.json
MTE_CONFIG := $(CONFIG_DIR)/mte_isolate_targets.json

.PHONY: all original asan guard-page guard-page-asan mte-isolate mte-isolate-asan configs \
        test-original-rce test-asan-blocks test-guard-page-blocks check-quicksafe check-glibc clean

all: original asan guard-page guard-page-asan mte-isolate mte-isolate-asan

$(BUILD) $(LOG_DIR) $(CONFIG_DIR) $(RUN_DIR):
	@mkdir -p $@

original: $(ORIGINAL_BIN)

asan: $(ASAN_BIN)

guard-page: check-quicksafe $(GUARD_BIN)

guard-page-asan: check-quicksafe $(GUARD_ASAN_BIN)

mte-isolate: check-glibc $(MTE_BIN)

mte-isolate-asan: check-glibc $(MTE_ASAN_BIN)

configs: $(GUARD_CONFIG) $(MTE_CONFIG)

$(ORIGINAL_BIN): $(VULN_SRC) | $(BUILD)
	@echo "[demo] 编译原始漏洞程序: $@"
	$(CC) $(CFLAGS) $< -o $@

$(ASAN_BIN): $(VULN_SRC) | $(BUILD)
	@echo "[demo] 使用 ASAN 编译漏洞程序: $@"
	$(CC) $(CFLAGS) $(ASAN_FLAGS) $< -o $@

$(GUARD_BIN): $(VULN_SRC) $(GUARD_CONFIG) $(PASS_SO) $(RUNTIME_LIB) | $(BUILD) $(LOG_DIR)
	@echo "[demo] 使用 guard page 编译漏洞程序（不使用 ASAN）: $@"
	QS_TARGET_CONFIG=$(GUARD_CONFIG) QS_PASS_LOG=$(LOG_DIR)/guard_page_pass_$(TS).log \
	  $(CC) $(CFLAGS) -fpass-plugin=$(PASS_SO) -Xclang -disable-O0-optnone \
	  $< -o $@ $(RUNTIME_LIB) -lstdc++ -lpthread

$(GUARD_ASAN_BIN): $(VULN_SRC) $(GUARD_CONFIG) $(PASS_SO) $(RUNTIME_LIB) | $(BUILD) $(LOG_DIR)
	@echo "[demo] 使用 guard page + ASAN 编译漏洞程序: $@"
	QS_TARGET_CONFIG=$(GUARD_CONFIG) QS_PASS_LOG=$(LOG_DIR)/guard_page_asan_pass_$(TS).log \
	  $(CC) $(CFLAGS) $(ASAN_FLAGS) -fpass-plugin=$(PASS_SO) -Xclang -disable-O0-optnone \
	  $< -o $@ $(RUNTIME_LIB) -lstdc++ -lpthread

$(MTE_BIN): $(VULN_SRC) $(MTE_CONFIG) $(MTE_PASS_SO) | $(BUILD) $(LOG_DIR)
	@echo "[demo] 使用 MTE isolate 编译漏洞程序（不使用 ASAN）: $@"
	QS_TARGET_CONFIG=$(MTE_CONFIG) QS_PASS_LOG=$(LOG_DIR)/mte_isolate_pass_$(TS).log QS_GLIBC_BUILD=$(GLIBC_BUILD) \
	  $(CC) $(CFLAGS) -fpass-plugin=$(MTE_PASS_SO) -Xclang -disable-O0-optnone \
	  -Wl,--dynamic-linker=$(GLIBC_LD) -Wl,-rpath,$(GLIBC_BUILD) \
	  -Wl,-rpath-link,$(GLIBC_LIBPATH) -L$(GLIBC_BUILD) \
	  $< -o $@ -Wl,--start-group $(GLIBC_BUILD)/libc.so $(GLIBC_BUILD)/libc_nonshared.a \
	  -Wl,--as-needed $(GLIBC_BUILD)/elf/ld.so -Wl,--no-as-needed -Wl,--end-group

$(MTE_ASAN_BIN): $(VULN_SRC) $(MTE_CONFIG) $(MTE_PASS_SO) | $(BUILD) $(LOG_DIR)
	@echo "[demo] 使用 MTE isolate + ASAN 编译漏洞程序: $@"
	QS_TARGET_CONFIG=$(MTE_CONFIG) QS_PASS_LOG=$(LOG_DIR)/mte_isolate_asan_pass_$(TS).log QS_GLIBC_BUILD=$(GLIBC_BUILD) \
	  $(CC) $(CFLAGS) $(ASAN_FLAGS) -fpass-plugin=$(MTE_PASS_SO) -Xclang -disable-O0-optnone \
	  -Wl,--dynamic-linker=$(GLIBC_LD) -Wl,-rpath,$(GLIBC_BUILD) \
	  -Wl,-rpath-link,$(GLIBC_LIBPATH) -L$(GLIBC_BUILD) \
	  $< -o $@ -Wl,--start-group $(GLIBC_BUILD)/libc.so $(GLIBC_BUILD)/libc_nonshared.a \
	  -Wl,--as-needed $(GLIBC_BUILD)/elf/ld.so -Wl,--no-as-needed -Wl,--end-group

$(GUARD_CONFIG): $(VULN_SRC) | $(CONFIG_DIR)
	@if [ -z "$(HEAP_LINE)" ] || [ -z "$(STACK_LINE)" ]; then echo "[demo] 失败: 未找到 QuickSafe 目标行"; exit 1; fi
	@printf '%s\n' '[' \
	  '  {"file":"src/vulnerable_server.c","line":$(HEAP_LINE),"kind":"heap","name":"network_command_heap","action":"heap-replace","mode":"overflow"},' \
	  '  {"file":"src/vulnerable_server.c","line":$(STACK_LINE),"kind":"stack","name":"stack_echo_buffer","action":"stack-promote","bytes":128,"mode":"overflow"}' \
	  ']' > $@

$(MTE_CONFIG): $(VULN_SRC) | $(CONFIG_DIR)
	@if [ -z "$(HEAP_LINE)" ]; then echo "[demo] 失败: 未找到 MTE isolate 目标行"; exit 1; fi
	@printf '%s\n' '[' \
	  '  {"file":"src/vulnerable_server.c","line":$(HEAP_LINE),"kind":"heap","name":"network_command_heap_mte","action":"heap-replace","mode":"overflow","allocator":"glibc-isolate"}' \
	  ']' > $@

check-quicksafe:
	@if [ ! -f "$(PASS_SO)" ] || [ ! -f "$(RUNTIME_LIB)" ]; then \
	  echo "[demo] QuickSafe 产物不存在，开始构建: $(QUICKSAFE_DEMO)"; \
	  $(MAKE) -C $(QUICKSAFE_DEMO) build; \
	fi

check-glibc:
	@if [ ! -f "$(GLIBC_BUILD)/libc.so" ]; then echo "[demo] 失败: GLIBC_BUILD 缺少 libc.so: $(GLIBC_BUILD)"; exit 1; fi
	@if [ ! -f "$(GLIBC_LD)" ]; then echo "[demo] 失败: GLIBC_BUILD 缺少动态加载器: $(GLIBC_LD)"; exit 1; fi
	@if ! nm -D "$(GLIBC_BUILD)/libc.so" | grep -q ' isolate_malloc@@'; then echo "[demo] 失败: libc.so 未导出 isolate_malloc"; exit 1; fi

test-original-rce: $(ORIGINAL_BIN) | $(RUN_DIR) $(LOG_DIR)
	@$(MAKE) run-poc SERVER_BIN=$(ORIGINAL_BIN)

test-asan-blocks: $(ASAN_BIN) | $(RUN_DIR) $(LOG_DIR)
	@$(MAKE) run-poc SERVER_BIN=$(ASAN_BIN)

test-guard-page-blocks: $(GUARD_BIN) | $(RUN_DIR) $(LOG_DIR)
	@$(MAKE) run-poc SERVER_BIN=$(GUARD_BIN)

.PHONY: run-poc
run-poc:
	@echo 0 | sudo tee /proc/sys/kernel/randomize_va_space > /dev/null
	@trap 'echo 2 | sudo tee /proc/sys/kernel/randomize_va_space > /dev/null' EXIT; \
	  rm -f $(RUN_DIR)/server.info; \
	  echo "=== 启动服务端: $(SERVER_BIN) ==="; \
	  $(SERVER_BIN) $(HOST) $(PORT) $(RUN_DIR) > $(LOG_DIR)/server.log 2>&1 & echo $$! > $(RUN_DIR)/server.pid; \
	  for i in 1 2 3 4 5 6 7 8 9 10; do [ -f $(RUN_DIR)/server.info ] && break; sleep 0.5; done; \
	  if [ ! -f $(RUN_DIR)/server.info ]; then echo "[demo] 服务未写出 server.info"; cat $(LOG_DIR)/server.log; exit 1; fi; \
	  echo "=== 攻击 ==="; \
	  $(PYTHON) $(ROOT)/rce_payload.py $(RUN_DIR)/server.info $(RUN_DIR); poc_code=$$?; \
	  echo "=== 服务端输出 ==="; \
	  cat $(LOG_DIR)/server.log; \
	  kill `cat $(RUN_DIR)/server.pid` 2>/dev/null || true; \
	  echo "=== 攻击脚本返回码: $$poc_code ==="; \
	  exit $$poc_code

clean:
	@echo "[demo] 清理 demo 构建产物"
	rm -rf $(BUILD) $(LOG_DIR)
