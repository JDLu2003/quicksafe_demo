# QuickSafe RCE Memory Demo

堆缓冲区溢出 → 函数指针劫持 → libc system() 调用。

## 项目结构

- `src/vulnerable_server.c` — 含漏洞 TCP 服务端，`memcpy` 无边界检查导致堆溢出覆盖函数指针
- `rce_payload.py` — 攻击脚本，构造 payload 将函数指针重定向至 libc `system()`
- `Makefile` — 六种构建变体（原始 / ASAN / guard page / guard page+ASAN / MTE isolate / MTE isolate+ASAN）

## 攻击原理

```
struct Request { char buffer[256]; void (*process)(char *); };

memcpy(req->buffer, payload, got);   // BUG: got 可达512，buffer只有256
req->process(req->buffer);           // process 被覆盖为 system()
                                     // 等价于 system("touch /path/file")
```

## 使用方法

```sh
# 1. 关闭 ASLR
echo 0 | sudo tee /proc/sys/kernel/randomize_va_space

# 2. 查找 system() 地址
nm -D /lib/aarch64-linux-gnu/libc.so.6 | grep -w system

# 3. 启动服务端获取 libc 基址
make original
./build/vulnerable_server.original 127.0.0.1 0 build/run &
PID=$(grep PID= build/run/server.info | cut -d= -f2)
grep libc /proc/$PID/maps | head -1
kill %1; wait

# 4. 计算 system() 地址（基址 + 偏移），填入 rce_payload.py 的 SYSTEM_ADDR

# 5. 运行攻击
make test-original-rce
```

## 构建

```sh
make original
make asan
make guard-page
make guard-page-asan
make mte-isolate GLIBC_BUILD=/path/to/glibc/build
make mte-isolate-asan GLIBC_BUILD=/path/to/glibc/build
```

`QUICKSAFE_DEMO` 可指定 quicksafe_demo 根路径，默认 `../..`。`GLIBC_BUILD` 可指定二次开发 glibc 的 build 目录。
