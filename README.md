# 光速测量实验 — STM32F103C8T6 + VL53L4CX

利用 VL53L4CX 多目标飞行时间 (Time-of-Flight) 激光传感器，测量光在空气中的传播速度和介质折射率。

> **分支说明**：`main` 分支为 VL53L0X 版本（单目标），`vl53l4cx` 分支为当前版本——使用 ST 官方 ULD 驱动，支持最多 4 目标同时检测，专为"透过介质的透射光 vs 前表面反射干扰"场景设计。

## 实验原理

VL53L4CX 发射 940nm 激光脉冲，SPAD 阵列对回波做**光子直方图计数**，单次测量可分离视场内最多 4 个独立反射目标。

### 多回波物理模型（本实验的核心）

光穿过介质打到反射板时，传感器同时收到多个回波：

```
回波①  介质前表面反射 — 只走空气，距离显示为前表面位置（干扰）
回波②  透射光穿过介质 → 反射板 → 再穿回（要测的）
回波③  介质内部多次反射（极弱，通常检测不到）
```

关键物理事实：**反射板是光路终点，透射回波必然是最远的有效目标**。程序自动选取"有效状态中距离最远的目标"，天然排除前表面干扰——无需猜测哪个是 Target[1]（目标数量会随介质/角度变化，位置不保证有序）。

### 空气中光速

在已知距离 $d$ 处放反射板，传感器内部按 $d = c_0 t/2$ 用真空光速换算距离。对"已知距离 vs 往返时间"做线性回归：

$$t = \frac{2}{c} \cdot d \quad\Rightarrow\quad c = \frac{2}{\text{斜率}}$$

往返时间由示值距离反算：$t = 2d / c_0$（皮秒级，100mm 对应 ~667ps）。

### 介质折射率

空气参考 $d_{ref}$ → 放入厚度 $L$ 介质测得 $d_{med}$（显示距离虚增，因为介质中光更慢）：

$$n = 1 + \frac{d_{med} - d_{ref}}{L}, \qquad v = \frac{c_0}{n}$$

程序内置合理性检查：$\Delta d$ 必须满足 $0 < \Delta d < 0.7L$（对应 $n < 1.7$），否则报错（说明目标选取错误或测量异常）。

## 高精度测量策略

数据稳定性的三个层次：

| 层 | 手段 | 参数 |
|----|------|------|
| 硬件积分 | Timing Budget = **200ms**（最长档） | 5Hz 硬件刷新率，光子积累最大化，直方图峰最尖锐 |
| 距离模式 | **LONG** 模式 | 最长测距 + 完整多目标直方图处理 |
| 软件滤波 | **截尾均值**：N 次采样排序，丢弃两端各 25%，平均中间 50% | 默认 N=32；跳变值只要少于 25% 完全不影响结果 |

单次完整读数 ~7 秒（32 样本 × 200ms）。串口输出的 `spr`（中间 50% 样本极差）是稳定性指标：正常 < 3mm，> 10mm 说明目标不稳。

**信号强度诊断**：每个目标带 `sig`（kcps 千光子/秒）。反射板（反光膜）的信号强度应比前表面回波强数倍——若透射目标 `sig` 过低，该数据点应作废。

## 硬件连接

| VL53L4CX | STM32F103C8T6 | 说明 |
|----------|---------------|------|
| VIN | 3.3V | 电源 |
| GND | GND | 地 |
| SCL | PB6 | I2C 时钟（软件 I2C，~330kHz 快速模式）|
| SDA | PB7 | I2C 数据 |
| GPIO1 | PA1 | 中断输出（预留，当前用 I2C 轮询）|
| XSHUT | PB0 | 关断控制（高=工作，上电自动复位传感器）|

| SPI LCD (ST7789 2.8" 240×320) | STM32 | 说明 |
|-------------------------------|-------|------|
| GND | GND | 地 |
| VCC | 3.3V | 电源 |
| SCL | PA5 | SPI1 时钟 |
| SDA | PA7 | SPI1 数据 (MOSI) |
| RES | PA8 | 复位（低有效）|
| DC | PA3 | 数据/命令 |
| CS | PA4 | 片选（低有效）|
| BLK | PB1 | 背光（高=开）|

| 其他 | STM32 | 说明 |
|------|-------|------|
| USB-TTL RX | PA9 (TX) | 串口输出 115200 8N1 |
| USB-TTL TX | PA10 (RX) | 串口输入 |
| LED | PC13 | 板载 LED（测量时翻转）|

> **无需外部上拉电阻**：I2C 驱动为推挽输出 + 方向切换架构（非开漏），SCL/SDA 直连即可。调试口 SWDIO=PA13 / SWCLK=PA14 保持空闲。

## 项目结构

```
light/
├── CMakeLists.txt            # CMake 主配置（ULD 告警放宽、include 路径）
├── CMakePresets.json         # Debug / Release 预设
├── stm32f103x8_flash.ld      # 链接脚本（栈检查 2KB）
├── flash.bat                 # ST-Link 一键烧录脚本（自动找 Release/Debug）
├── Src/
│   ├── main.c                # 主程序：命令解析 + 截尾均值滤波 + LCD 布局
│   ├── i2c.c                 # 软件 I2C 快速模式（直接 CRL 寄存器方向切换）
│   ├── uart.c                # USART1 + 迷你 printf（无浮点，省 7KB flash）
│   ├── lcd.c                 # ST7789 驱动 + 8×16 字库
│   ├── delay.c               # SysTick 1ms + millis()（HCLK 72MHz 时基）
│   ├── stm32f10x_it.c        # 中断向量
│   ├── system_stm32f10x.c / startup_stm32f103xx.S / syscall.c / sysmem.c
├── Inc/                      # delay.h i2c.h uart.h lcd.h stm32f10x_conf.h ...
├── VL53L4CX_ULD/             # ST 官方超轻量驱动（22 个文件，C++）
│   ├── vl53l4cx_api*.cpp     #   API 层（init/校准/预设模式）
│   ├── vl53l4cx_core*.cpp    #   核心状态机 + 寄存器流
│   ├── vl53l4cx_hist_*.cpp   #   直方图多目标分离算法
│   ├── vl53l4cx_nvm.cpp      #   出厂校准数据读取
│   ├── vl53l4cx_wait.cpp     #   超时轮询
│   ├── vl53l4cx_platform_stm32.cpp  # ★ 移植的平台层（I2C/时基/XSHUT）
│   ├── vl53l4cx_sensor.cpp/h # ★ C 封装（L4_Init/Poll/最远目标选择）
│   └── vl53l4cx_class.h      #   修改过的类头（剥离 Arduino 依赖）
├── Libraries/                # STM32 标准外设库 + CMSIS
├── cmake/                    # files.cmake / flags.cmake / 工具链
└── tools/                    # monitor.py 实时监控 / analyze.py 离线分析
```

★ 标记的三个文件是移植核心——其余 ULD 文件与 [stm32duino/VL53L4CX](https://github.com/stm32duino/VL53L4CX) 逐字节一致。

## 编译与烧录

### 编译（STM32CubeIDE for VS Code 扩展）

1. VS Code 打开 `light/` 文件夹
2. 构建配置选 **Release**（`-Os`，Flash 占用 75%）
3. `Ctrl+Shift+B` 构建，生成 `build/Release/light.elf/.hex`

> Flash 用量 ~48KB/64KB。Debug 构建（-O0）会溢出 64KB，请用 Release。

### 烧录（ST-Link，SWD）

**一键脚本**：双击 `flash.bat`（自动优先烧 Release 产物，回退 Debug）。

**命令行**：

```bash
"C:\...\STM32_Programmer_CLI.exe" -c port=swd -w build/Release/light.elf -v -Rst
```

**接线**：SWDIO→PA13，SWCLK→PA14，GND→GND（3.3V 板子已供电可不接）。

## 串口命令（115200 8N1）

上电自动开始连续测量（约 1 秒一个滤波读数，LCD 同步显示）。

| 命令 | 说明 |
|------|------|
| `HELP` | 帮助 |
| `CONT` / `STOP` | 连续测量 开/关 |
| `MEAS <mm>` | 空气光速：在已知距离处采集数据点 |
| `CALC` | 线性回归 → 光速 + 误差 |
| `CLEAR` | 清空空气数据 |
| `REF` | 介质测量：采空气参考（无介质时执行）|
| `MAT <mm>` | 介质测量：放入厚度 L 介质后执行 → 折射率 |
| `AVG <n>` | 过采样次数 3~50（默认 32）|

### 输出格式

```
CONT,156,1040,520,tgts=2,t0=52mm/s0/sig15kcps,t1=156mm/s0/sig240kcps,spr=2,avg=32
      │    │    │         │        │                    │                 └过采样数
      │    │    │         │        │                    └中间50%样本极差(稳定性)
      │    │    │         │        └各目标: 距离/状态/信号强度
      │    │    │         └目标数
      │    │    └单程时间 ps
      │    └往返时间 ps
      └滤波后距离 mm

DATA,<已知mm>,<示值mm>,<往返ps>,<单程ps>          # MEAS 采集点
RESULT_AIR,<斜率>,<截距>,<光速m/s>,<误差%>        # CALC 结果
RESULT_MED,<厚度>,<t_ref>,<t_med>,<n>,<v_m/s>     # MAT 结果
```

## 测量步骤

### 空气光速（每点 ~7 秒）

1. 传感器固定，前方放反射板（反光膜最佳，白纸亦可）
2. 在 5~6 个不同距离（如 100/150/200/250/300mm）依次 `MEAS <距离>`
3. `CALC` → 光速值 + 相对误差（典型 < 1%）
4. 观察 `spr` 和 `sig`：`spr`<3mm 且 `sig` 数百 kcps 为优质数据点

### 介质折射率

1. **未放介质**时执行 `REF`（采空气参考）
2. 光路中放入已知厚度 L 的介质（水槽/玻璃块，尽量贴住传感器）
3. `MAT <L>` → 折射率 n + 介质光速
4. `Δd` 异常（≤0 或 >0.7L）会报错并拒绝输出——此时检查目标选择

### 建议介质

| 介质 | 理论 n |
|------|--------|
| 水 | 1.333 |
| 石蜡油 | 1.473 |
| 亚克力 | 1.48~1.49 |
| 冕牌玻璃 | 1.52 |

## 软件架构要点（开发者）

- **软件 I2C（~330kHz 快速模式）**：规避 F103 硬件 I2C 著名 errata；SDA 方向切换用直接 CRL 寄存器写（~30 周期 vs GPIO_Init ~150 周期）；16 位寄存器地址（VL53L4CX 格式：regH, regL 大端）
- **无全局 C++ 构造**：传感器对象 placement new 到静态缓冲（aligned 8），避免链接器拖入 atexit/malloc/new-delete 全套（省 ~2.5KB）
- **迷你 UART_Printf**：自实现 %d/%u/%x/%s/%c/%lu，绕开 newlib vsnprintf 无条件链接的 ~7KB dtoa 浮点代码；浮点输出用 `fmt_float` 定点格式化（×10^n 手动转换）
- **LCD 防闪烁**：静态布局只画一次，数值区域局部 FillRect 覆盖更新
- **C/C++ 混链**：main.c 纯 C，ULD 是 C++；接口层 `extern "C"`（vl53l4cx_sensor.h），链接 `-lstdc++ -lsupc++`
- **XSHUT 复位**：L4_Init 里拉低 10ms → 拉高等 1.5s（数据手册要求 1.2s 启动）→ WaitDeviceBooted → DataInit → LONG 模式 → 200ms TB → StartMeasurement

## 已知约束

- Flash 75% / RAM 71%（含 2KB 栈检查 + 512B 堆检查）：功能已收敛，加新特性前先看余量
- GPIO1（PA1）已预留中断输入但未启用——数据就绪用 I2C 轮询（每 ~200μs）；若要提速可改中断驱动
- `VL53L4CX_MultiRangingData_t` 为静态全局（不在栈上），栈峰值来自 ULD 调用链，已验证 2KB 检查下无溢出

## 上位机工具

```bash
pip install pyserial numpy matplotlib

python tools/monitor.py --port COM3      # 实时监控 + 动态绘图
python tools/analyze.py --plot xxx.csv   # 离线分析
```

> monitor.py 的解析格式仍是 VL53L0X 时代的 3 字段 `CONT,d,t`；当前固件输出扩展字段（tgts/t0/t1/spr），图表可用但新增字段未显示——待更新。

## 参考

- [PhysicsOpenLab — Light Speed Measure with ToF Sensor](https://physicsopenlab.org/2018/09/21/light-speed-measure-with-a-time-of-flight-tof-sensor/)
- [stm32duino/VL53L4CX](https://github.com/stm32duino/VL53L4CX)（ULD 驱动来源）
- [UM2923 — VL53L4CX ULD 用户手册](https://www.st.com/resource/en/user_manual/um2923-a-guide-to-using-the-vl53l4cx-timeofflight-sensor-with-extended-distance-measurement-stmicroelectronics.pdf)
- [VL53L4CX Datasheet](https://www.st.com/resource/en/datasheet/vl53l4cx.pdf)
