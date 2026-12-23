# 光速测量实验 — STM32F103C8T6 + VL53L4CX

本分支 `vl53l4cx_newUI` 包含单片机固件和浏览器实验终端，支持实时显示、空气标定和等时间移板测量。实验数据由开发板通过 Micro-USB 虚拟串口传输。ST-LINK 用于 SWD 烧录。

## 使用实验终端

1. 按下文接线并烧录 Release 固件。用支持数据传输的 Micro-USB 线接入电脑。开发板的 USB 数据端需接至 PA11 和 PA12。
2. 在电脑端用支持 Web Serial 的 Chrome 或 Edge 打开 [tools/time-lab.html](tools/time-lab.html)。同目录保留 `time-model.js` 和 `time-ui.js`。连接对应的串口，检查帧计数与回波状态。
3. 在空气中改变反射板位置，每处停稳后输入尺量板位（cm）并采点。用至少两个不同位置的时间示值拟合直线。若斜率 k 以 ps/cm 计，空气等效速度为 2×10¹⁰/k m/s。终端用 2×10⁹ d/c₀ 将测距值 d（mm）换算成往返时间（ps），测量尺度依赖已知的真空光速 c₀。
4. 在介质实验页填入实测空气速度 vₐ（m/s）。样品紧贴发射口，填写长度 L 和板位 xₘ，点击“记录当前时间”。取走样品，向外移板，待 32 帧窗口更新、示值与记录时间匹配后填写 xₐ。三个长度均为 cm。终端计算相对群折射率 nᵣ = 1 + (xₐ − xₘ)/L 和介质速度 vₐ/nᵣ。每组单独记录。
5. 关闭或刷新前导出 JSONL 原始帧。另存介质各组的材料、长度、两次板位和参考时间。手填表格保存在当前浏览器的本地存储中。

## 数据传输与筛选

网页通过 `RAW` 开启逐帧模式。固件发送 `FRAME,序号,毫秒计时,返回码,目标数[,距离mm/状态/信号/环境光...]`，信号与环境光以 0.1 Mcps 计。单帧预算为 200 ms，每帧最多包含 4 个目标。空气采点使用 `MARK` 划定边界，跳过第一帧后收集新帧。

电脑筛除错误帧、无效目标和范围外的读数。距离排序后，间隔超过 12 mm 即另分一组。先按读数个数和信号强度筛选，再优先取较远的候选组。选定组两端各去掉四分之一（向下取整），对余下读数求平均。显示波动按该组截尾前的极差换算。调节时小幅移动反射板，核对所选回波是否随板移动。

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
| Micro-USB D− | PA11 | USB CDC 数据线（板上已连接） |
| Micro-USB D+ | PA12 | USB CDC 数据线（板上已连接） |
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
│   ├── main.c                # 命令解析、逐帧采集及 LCD 显示
│   ├── usb_cdc.c             # USB CDC 虚拟串口
│   ├── i2c.c                 # 软件 I2C 快速模式（直接 CRL 寄存器方向切换）
│   ├── uart.c                # USB CDC 文本协议的迷你 printf（无浮点，省 7KB flash）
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
└── tools/                    # time-lab.html、time-model.js、time-ui.js 及旧版 Python 工具
```

## 编译与烧录

将 CMake、Ninja 和 GNU Arm Embedded 工具链加入 PATH，在本目录执行

```sh
cmake --preset Release
cmake --build --preset Release
```

生成 `build/Release/light.elf` 和 `light.hex`。ST-LINK 通过 SWDIO（PA13）、SWCLK（PA14）和 GND 连接供电正常的开发板。使用 STM32CubeProgrammer 写入 ELF 并校验，或在 Windows 运行 `flash.bat`。可将 STM32_Programmer_CLI.exe 加入 PATH，或用环境变量 STM32_PROGRAMMER_CLI 指定完整文件路径。

## 旧版板端汇总协议

网页使用 RAW，以下命令用于独立串口调试。板端 REF/MAT 和网页的等时间移板法采用不同流程。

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

## 软件架构要点（开发者）

- **软件 I2C（~330kHz 快速模式）**：规避 F103 硬件 I2C 著名 errata；SDA 方向切换用直接 CRL 寄存器写（~30 周期 vs GPIO_Init ~150 周期）；16 位寄存器地址（VL53L4CX 格式：regH, regL 大端）
- **无全局 C++ 构造**：传感器对象 placement new 到静态缓冲（aligned 8），避免链接器拖入 atexit/malloc/new-delete 全套（省 ~2.5KB）
- **迷你 UART_Printf**：自实现 %d/%u/%x/%s/%c/%lu，绕开 newlib vsnprintf 无条件链接的 ~7KB dtoa 浮点代码；浮点输出用 `fmt_float` 定点格式化（×10^n 手动转换）
- **LCD 防闪烁**：静态布局只画一次，数值区域局部 FillRect 覆盖更新
- **C/C++ 混链**：main.c 纯 C，ULD 是 C++；接口层 `extern "C"`（vl53l4cx_sensor.h），链接 `-lstdc++ -lsupc++`
- **XSHUT 复位**：L4_Init 里拉低 10ms → 拉高等 1.5s（数据手册要求 1.2s 启动）→ WaitDeviceBooted → DataInit → LONG 模式 → 200ms TB → StartMeasurement


## 旧版 Python 上位机工具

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
