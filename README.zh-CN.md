# SDForge

**面向 Linux 的只读 SD/MMC 硬件协议读卡与检测工具。**

SDForge 复用 Linux 板卡已有的 MMC 控制器，也可以通过 GPIO 软件 SPI 模拟读卡器端的
SD 协议行为，从而识别、读取真实存储卡、解码寄存器和记录协议响应。它不模拟虚拟 SD 卡，
也不要求专用编程器。

> **状态：v0.5.0 工程重构版。** 代码已模块化，主机单元测试、CLI 集成测试及
> ASan/UBSan 测试通过。硬件验证范围仍有限，GPIO SPI 和 pinmux 写入尚未完成实机验证。
> 请先阅读 [docs/roadmap.md](docs/roadmap.md)（英文）。

## 核心特性

- **Native First**：优先通过 sysfs、debugfs 和 `MMC_IOC_CMD` 使用内核 MMC
  子系统。
- **GPIO Rescue**：只有原生控制器无法完成任务时，才接管 GPIO 引脚做软件 SPI。
- **Knowledge Driven**：`sdforge help cmd56`、`sdforge search erase`、
  `sdforge explain csd`，不需要背命令编号。
- **Evidence Based**：识别结果带来源和置信度，不把推测当结论。
- **Hardware Reuse**：不要求购买专用编程器。
- **默认只读**：代码库中**没有**写入、擦除、锁卡或厂商写入路径。

| 能力 | 原生 sysfs | 原生 ioctl | USB 读卡器 | GPIO SPI |
|---|---|---|---|---|
| 枚举设备 | 是 | — | 仅块设备 | — |
| CID/CSD/SCR/SSR/OCR | 是 | 读命令 | 否 | 是 |
| eMMC EXT_CSD | 若 sysfs 暴露 | CMD8 读取路径 | 否 | 未定义 |
| 寄存器解码与 CRC | 是 | 是 | 否 | 是 |
| 任意命令 | 否 | 是（策略检查） | 否 | 是（策略检查） |
| 块读取 | 通过块设备 | 块设备/ioctl | 是 | CMD17 |
| 容量/稳定性/延迟诊断 | 是 | 是 | 有限 | 是 |
| JSONL 协议追踪 | — | 是 | — | 是 |
| 写入 | **从不** | **从不** | **从不** | **从不** |

## 构建

依赖：Linux、C11 编译器、GNU make、内核头文件。无外部运行时库。

```sh
make                  # 生成 build/sdforge
make test             # 157 个单元检查 + CLI 集成测试
make check            # ASan/UBSan 重新构建并测试
make static           # 静态构建（需要 glibc 静态库）
make install          # 默认 PREFIX=/usr/local
```

交叉编译：

```sh
make clean
make CROSS_COMPILE=arm-linux-gnueabihf-
# 或
make CC=aarch64-linux-gnu-gcc LDFLAGS=-static
```

安装后二进制位于 `bin/sdforge`，数据库位于
`share/sdforge/database/`。也可以通过 `SDFORGE_DB` 指定数据库目录。

## 快速开始

```sh
./build/sdforge list
./build/sdforge identify /sys/bus/mmc/devices/mmc0:0001
./build/sdforge --json identify /sys/bus/mmc/devices/mmc0:0001 | jq .
./build/sdforge get /sys/bus/mmc/devices/mmc0:0001 cid
sudo ./build/sdforge --ioctl status /dev/mmcblk0 0x0001
./build/sdforge diag /dev/mmcblk0 registers
sudo ./build/sdforge diag /dev/mmcblk0 capacity --samples 16
./build/sdforge help cmd56
./build/sdforge search erase
./build/sdforge explain ext_csd
./build/sdforge db verify
./build/sdforge platform info
```

在开发机的真实 eMMC 上，`identify` 会输出 CID/CSD/OCR 及数据库证据。该
eMMC 的 CID/CSD CRC 字段为 0，SDForge 会显示 `crc=not set`，而不是悄悄修正。

## 诊断

`diag` 全部为只读检查：

- `capacity`：比较 CSD 容量、块设备大小，并用有界二分查找最高可读 LBA。
- `registers`：CID/CSD/SCR CRC 校验，与 sysfs 名称、日期、OCR、块大小交叉检查。
- `stability`：重复读取同一块，检测内容变化和相邻块重复。
- `latency`：min/p50/p95/p99/max 统计。
- `fingerprint`：扫描前几个块的已知特征和本地数据库（目前有 CBM3080）。
- `all`：一次运行以上检查。

每条 finding 带严重级别和解释。finding 是证据，不是结论：没有已知特征并不
证明卡是正品，长尾延迟也不一定意味着故障。

## 协议与安全

- `get`/`status`/`rawcmd` 可以使用 `MMC_IOC_CMD`。内置命令知识库把命令分为
  只读、改变状态、写入、厂商、破坏性五类；写入/破坏性命令会被拒绝，未知命令
  需要 `--unsafe`，改变状态的命令可以用 `--yes` 跳过确认。
- 传输层拒绝任何 `SF_DATA_WRITE`，即使未来 CLI 请求写入。
- GPIO 路径必须显式 `--spi`；如果检测到已挂载的 `/dev/mmcblk*`，除非 `--yes`，
  否则拒绝启动。不会自动解绑驱动。
- Pinmux 修改是板级、低置信度实验：默认 dry-run，写入需要
  `--apply --yes`。rescue shell 退出时恢复保存值；独立命令需显式 `--restore`。
- 本项目不会挂载、格式化、擦除、锁卡或写入任何卡。

详见 [docs/protocol.md](docs/protocol.md) 与 [docs/rescue.md](docs/rescue.md)。

## 知识库与数据库

命令表覆盖 SD/MMC 命令 0–59 及常用 ACMD，包含参数、响应、数据长度、版本、
SPI 差异、状态限制、副作用和风险等级。`database/protocol.tsv` 提供较长的
注释与来源。`explain` 支持 `cid`、`csd`、`scr`、`ocr`、`ssr`、`ext_csd`、
`spi`、`capacity`、`safety`、`trace`、`database`、`rescue`。

数据库是 key-first TSV，必须有 `source` 和 `confidence`。目前只包含本项目
实际观察到的样本和公开协议事实，没有复制第三方厂商数据库。CID 匹配只是
“样本匹配”，不是 NAND/主控来源的证明。

详见 [docs/database.md](docs/database.md) 与
[database/README.md](database/README.md)。

## 目录结构

```
include/sdforge/   公共接口
src/core/          工具、日志、JSON、JSONL trace
src/device/        sysfs 与块设备发现
src/transport/     sysfs、block、MMC ioctl、GPIO SPI、MMIO stub
src/protocol/      CRC、SPI 帧、SD/MMC 状态机、命令知识库
src/decoder/       CID/CSD/SCR/OCR/SSR/EXT_CSD 解码
src/database/      TSV 加载与校验
src/diagnostics/   只读诊断与报告
src/platform/      板级 profile 与 pinmux 实验
src/cli/           命令、传输装配、REPL
database/          证据数据库
tests/             单元测试、CLI 测试、sysfs fixture
docs/              架构、协议、抢救、调研、路线图
```

旧版 v0.4 单文件原型保留在 git 历史（提交 `092e0dbd9c`），便于回归对照。

## 已知限制

- GPIO SPI、pinmux 写入及更全面的容量、稳定性和延迟诊断仍需实机验证。
  不得接管已挂载或承载根文件系统的卡。
- MMIO GPIO 后端刻意禁用：RV1103 的 GPIO bank 基地址/寄存器布局尚未核实。
- 原生 ioctl 的可用性取决于主机驱动；遇到 CID/CSD 数据读取超时时回退到 sysfs 解码。
- EXT_CSD 解码有单元测试，CMD8 读取路径未被 CI 执行。
- 数据库很小且保守，不是厂商查询神器。
- 块设备读取没有用户态超时；内核块层卡死时进程可能阻塞。SPI 命令有超时。
- trace 可能包含卡序列号和数据，分享前请检查。

## 参与贡献

欢迎提交 bug、fixture 捕获和硬件验收报告。添加数据库行前请阅读
[CONTRIBUTING.md](CONTRIBUTING.md) 的证据政策。安全问题见
[SECURITY.md](SECURITY.md)。

## 许可证

GPL-2.0-only，见 [LICENSE](LICENSE) 与 [NOTICE](NOTICE)。
