Benchmarks
==========

eggshell compared with Linux running the same unmodified binaries, on the same
QEMU `microvm` machine, with the same userland.

Setup
-----

|                  | eggshell                                                | Linux                           |
|------------------|---------------------------------------------------------|---------------------------------|
| kernel           | eggshell (this tree, `tamago` go1.27.3)                 | Ubuntu 7.0.0-38-generic         |
| root file system | `rootfs/amd64.tar` embedded in the kernel               | `rootfs/amd64.tar` as initramfs |
| host             | 8 vCPU Intel i7-1165G7 @ 2.80GHz                        | same                            |
| machine          | QEMU 11.1.3 `microvm`, 1 vCPU, 2 GiB, `-cpu host` (KVM) | same                            |
| networking       | virtio-net, gVisor TCP/IP                               | virtio-net, Linux TCP/IP        |
| boot arguments   | `quiet ssh=0`                                           | `quiet`                         |

```sh
# Linux kernel taken from Ubuntu 26.04.1 LTS
./bench/run.py --linux vmlinuz-7.0.0-38-generic --rounds 3 | tee results.md
```

Results
-------

> [!WARNING]
> This project is at its early stages and therefore experimental.

| benchmark (KVM) | unit | eggshell | Linux | eggshell vs Linux |
|---|---|---:|---:|---:|
| cpu_xorshift_50M | ms | 135.91 | 137.56 | 1.01× faster |
| clock_gettime | ns | 10.37 | 14.72 | 1.42× faster |
| thread_create_join | us | 12.68 | 26.28 | 2.07× faster |
| condvar_pingpong | us | 2.48 | 6.68 | 2.69× faster |
| page_fault | ns/page | 806.84 | 849.31 | 1.05× faster |
| file_write | MB/s | 9,240.57 | 6,666.40 | 1.39× faster |
| unix_latency | us | 3.10 | 3.18 | 1.03× faster |
| file_write_4k | MB/s | 5,833.13 | 5,269.27 | 1.11× faster |
| file_write_64k | MB/s | 10,514.10 | 7,003.49 | 1.50× faster |
| file_write_1024k | MB/s | 7,907.67 | 6,960.56 | 1.14× faster |
| shell-loop-100k | ms | 167.60 | 176.70 | 1.05× faster |
| rm-go-src | ms | 15.90 | 21.00 | 1.32× faster |
| gzip-go-binary | ms | 957.00 | 966.40 | 1.01× faster |
| gunzip-go-binary | ms | 130.20 | 131.40 | 1.01× faster |
| go-build-hello | ms | 7,379.70 | 7,444.20 | 1.01× faster |
| boot to init | ms | 63.10 | 403.30 | 6.39× faster |
| null_syscall | ns | 300.31 | 87.19 | 3.44× slower |
| fork_exit_wait | us | 36.22 | 25.26 | 1.43× slower |
| fork_exec_wait | us | 361.50 | 128.45 | 2.81× slower |
| memset_bandwidth | MB/s | 42,001.78 | 42,245.71 | 1.01× slower |
| mmap_touch_munmap | us | 3.06 | 2.42 | 1.26× slower |
| open_close | us | 1.15 | 0.61 | 1.89× slower |
| stat | us | 1.12 | 0.39 | 2.87× slower |
| file_read | MB/s | 10,621.27 | 11,429.64 | 1.08× slower |
| pipe_latency | us | 3.57 | 1.99 | 1.79× slower |
| tcp_latency | us | 11.23 | 5.66 | 1.98× slower |
| pipe_bandwidth | MB/s | 7,737.17 | 10,195.52 | 1.32× slower |
| unix_bandwidth | MB/s | 8,519.56 | 10,617.37 | 1.25× slower |
| tcp_bandwidth | MB/s | 3,616.28 | 8,202.39 | 2.27× slower |
| file_rewrite_4k | MB/s | 5,837.50 | 11,281.33 | 1.93× slower |
| file_read_4k | MB/s | 5,932.20 | 8,635.91 | 1.46× slower |
| file_rewrite_64k | MB/s | 10,536.66 | 13,479.17 | 1.28× slower |
| file_read_64k | MB/s | 10,559.50 | 11,505.13 | 1.09× slower |
| file_rewrite_1024k | MB/s | 9,791.72 | 13,944.39 | 1.42× slower |
| file_read_1024k | MB/s | 7,980.26 | 11,383.69 | 1.43× slower |
| exec-500 | ms | 62.20 | 44.30 | 1.40× slower |
| exec-dynamic-200 | ms | 35.00 | 26.70 | 1.31× slower |
| small-files-2000 | ms | 26.00 | 23.00 | 1.13× slower |
| tar-go-src | ms | 39.70 | 34.20 | 1.16× slower |
| untar-go-src | ms | 87.10 | 66.90 | 1.30× slower |
| redis SET | req/s | 66,800.27 | 126,422.25 | 1.89× slower |
| redis GET | req/s | 68,917.99 | 125,786.16 | 1.83× slower |
| redis INCR | req/s | 67,430.88 | 125,470.52 | 1.86× slower |
| redis LPUSH | req/s | 63,251.11 | 111,982.08 | 1.77× slower |
| redis LRANGE_100 | req/s | 32,020.49 | 39,215.69 | 1.22× slower |
| redis-p16 SET | req/s | 589,275.19 | 763,358.81 | 1.30× slower |
| redis-p16 GET | req/s | 693,962.56 | 932,835.81 | 1.34× slower |
