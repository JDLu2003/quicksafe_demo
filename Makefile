ROOT := $(CURDIR)
BUILD := $(ROOT)/build
CXX ?= clang++
LLVM_CONFIG ?= llvm-config

# 当前机器架构（仅本机构建，不支持交叉编译）
ARCH := $(shell uname -m)

# 产出文件（build/ 下只放这三个文件）
PASS_SO := $(BUILD)/QuickSafePass.so
MTE_PASS_SO := $(BUILD)/QuickSafeMtePass.so
RUNTIME_LIB := $(BUILD)/libqs_runtime.a
EXAMPLE_JSON := $(BUILD)/example.json

.PHONY: build clean

# 构建全部产出：Pass 插件 + Runtime 静态库 + 示例配置
build: $(PASS_SO) $(MTE_PASS_SO) $(RUNTIME_LIB) $(EXAMPLE_JSON)
	@echo ""
	@echo "[build] 全部构建完成（架构: $(ARCH)）"
	@echo "[build]   Pass 插件:   $(PASS_SO)"
	@echo "[build]   MTE Pass 插件: $(MTE_PASS_SO)"
	@echo "[build]   Runtime 库:  $(RUNTIME_LIB)"
	@echo "[build]   示例配置:    $(EXAMPLE_JSON)"

$(BUILD):
	@echo "[build] 创建输出目录: $(BUILD)"
	mkdir -p $@

# 构建 LLVM Pass 插件（当前机器架构，编译期或 LTO 链接期加载）
$(PASS_SO): pass/QuickSafePass.cpp | $(BUILD)
	@echo "[build] 编译 Pass 插件（源: pass/QuickSafePass.cpp）"
	$(CXX) -std=c++17 -fPIC -shared $< -o $@ $$($(LLVM_CONFIG) --cxxflags --ldflags)
	@echo "[build] Pass 插件构建完成: $@"

$(MTE_PASS_SO): pass/QuickSafeMtePass.cpp pass/QuickSafePass.cpp | $(BUILD)
	@echo "[build] 编译 MTE Pass 插件（源: pass/QuickSafeMtePass.cpp）"
	$(CXX) -std=c++17 -fPIC -shared $< -o $@ $$($(LLVM_CONFIG) --cxxflags --ldflags)
	@echo "[build] MTE Pass 插件构建完成: $@"

# 构建隔离分配器静态库（当前机器架构，链接进目标程序提供 qs_isolated_malloc_mode/qs_free 等符号）
$(RUNTIME_LIB): runtime/qs_runtime.cpp runtime/qs_runtime.h | $(BUILD)
	@echo "[build] 编译 Runtime 源文件（源: runtime/qs_runtime.cpp）"
	$(CXX) -std=c++17 -g -O0 -pthread -c runtime/qs_runtime.cpp -o $(BUILD)/qs_runtime.o
	@echo "[build] 归档为静态库: $@"
	ar rcs $@ $(BUILD)/qs_runtime.o
	@echo "[build] Runtime 静态库构建完成: $@"

# 生成示例配置文件（供 tests/test.c 使用，演示目标分配点配置格式）
$(EXAMPLE_JSON): | $(BUILD)
	@echo "[build] 生成示例配置文件: $@"
	@printf '%s\n' \
	  '[' \
	  '  {"file":"test.c","line":6,"kind":"heap","name":"target_heap","action":"heap-replace","mode":"underflow"},' \
	  '  {"file":"test.c","line":9,"kind":"stack","name":"target_stack","action":"stack-promote","bytes":4096,"mode":"underflow"}' \
	  ']' > $@
	@echo "[build] 示例配置生成完成: $@"

# 清理全部构建产物
clean:
	@echo "[build] 清理构建目录: $(BUILD)"
	rm -rf $(BUILD)
