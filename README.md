# 光速测量实验 — STM32F103C8T6 + VL53L0X

利用 VL53L0X 飞行时间 (Time-of-Flight) 激光测距传感器，测量光在不同介质中的传播速度和折射率。

## 实验原理

VL53L0X 传感器发射 940nm 激光脉冲，通过 SPAD 雪崩二极管接收反射光，测量往返飞行时间 $t$，内部按 $d = c_0 \cdot t / 2$（$c_0$ 为真空光速）转换为距离。

### 空气中光速

在已知距离 $d_{actual}$ 处放置反射板，读取传感器示值 $d_{sensor}$：

$$d_{sensor} = \frac{c_0}{c_{air}} \cdot d_{actual}$$

对多组数据做线性回归，斜率 $a = c_0 / c_{air}$，则 $c_{air} = c_0 / a$。

### 介质折射率

先测空气路径参考值 $d_{ref}$，再放入厚度 $L$ 的介质测得 $d_{med}$：

$$\Delta d = d_{med} - d_{ref} = L \cdot (n - 1)$$

$$n = 1 + \frac{\Delta d}{L}, \quad v = \frac{c_0}{n}$$

## 硬件连接

| VL53L0X | STM32F103C8T6 | 说明 |
|---------|---------------|------|
| VIN     | 3.3V          | 电源 |
| GND     | GND           | 地 |
| SCL     | PB6           | I2C 时钟 (软件 I2C) |
| SDA     | PB7           | I2C 数据 (软件 I2C) |
| GPIO1   | PA1           | 中断输出 (数据就绪时拉低) |
| XSHUT   | PB0           | 关断控制 (高=工作 低=关断) |

| SPI LCD (ST7789) | STM32 | 说明 |
|------------------|-------|------|
| GND  | GND  | 地 |
| VCC  | 3.3V | 电源 |
| SCL  | PA5  | SPI1 时钟 |
| SDA  | PA7  | SPI1 数据 (MOSI) |
| RES  | PA8  | 复位 (低有效) |
| DC   | PA3  | 数据/命令 |
| CS   | PA4  | 片选 (低有效) |
| BLK  | PB1  | 背光 (高=开) |

| 其他 | STM32 | 说明 |
|------|-------|------|
| USB-TTL RX | PA9 (TX) | UART 输出 |
| USB-TTL TX | PA10 (RX) | UART 输入 |
| LED  | PC13  | 板载 LED (状态指示) |
| 按键 | PA0   | 触发单次测量 (可选) |

> I2C 引脚需外接 4.7kΩ 上拉电阻至 3.3V。

## 项目结构

```
light/
├── CMakeLists.txt           # CMake 主配置
├── CMakePresets.json        # CMake 预设 (Debug/Release)
├── stm32f103x8_flash.ld     # 链接脚本 (64K Flash, 20K RAM)
├── Src/                     # 源文件
│   ├── main.c               # 主程序 (测量逻辑 + 命令解析)
│   ├── delay.c              # SysTick 延时 + millis()
│   ├── i2c.c                # 软件 I2C (bit-bang, PB6/PB7)
│   ├── vl53l0x.c            # VL53L0X ToF 传感器驱动
│   ├── uart.c               # USART1 驱动 (PA9/PA10, 115200 8N1)
│   ├── stm32f10x_it.c       # 中断处理
│   ├── system_stm32f10x.c   # 系统初始化 (CMSIS)
│   ├── startup_stm32f103xx.S # 启动代码 (GCC)
│   ├── syscall.c            # newlib 系统调用
│   └── sysmem.c             # newlib 内存
├── Inc/                     # 头文件
│   ├── delay.h, i2c.h, uart.h
│   ├── vl53l0x.h, vl53l0x_def.h
│   ├── stm32f10x_conf.h, stm32f10x_it.h
├── Libraries/               # STM32 标准外设库 + CMSIS
├── cmake/                   # CMake 构建配置
│   ├── files.cmake          # 源文件列表
│   ├── flags.cmake          # 编译选项
│   ├── gcc-arm-none-eabi.cmake # 工具链
│   └── target.cmake         # 目标定义
└── tools/
    ├── analyze.py           # Python 数据采集与分析
    └── requirements.txt     # Python 依赖
```

## 编译方法

### 使用 STM32CubeIDE for VS Code Extension (推荐)

1. 在 VS Code 中打开 `light/` 文件夹
2. 确保已安装 STM32CubeIDE for VS Code Extension
3. 选择构建配置: Debug 或 Release
4. 点击 Build (或 `Ctrl+Shift+B`)
5. Build 后自动生成 `build/Debug/light.hex`

### ST-Link 烧录

**方法一: 一键烧录脚本 (推荐)**

Build 完成后，双击项目根目录的 `flash.bat`，自动通过 ST-Link 烧录。

**方法二: 命令行**

```bash
# 使用 STM32CubeProgrammer CLI (SWD 方式)
"C:\Users\airmor\AppData\Local\stm32cube\bundles\programmer\2.23.0\bin\STM32_Programmer_CLI.exe" ^
  -c port=swd -w build/Debug/light.elf -v -Rst
```

**方法三: STM32CubeProgrammer GUI**

1. 打开 STM32CubeProgrammer
2. 左上角选择 ST-LINK，点击 Connect
3. 右侧 File Browser 加载 `build/Debug/light.elf`
4. 点击 Download 烧录

**ST-Link 接线:**

| ST-Link | STM32F103C8T6 |
|---------|---------------|
| SWDIO   | PA13 (SWDIO) |
| SWCLK   | PA14 (SWCLK) |
| GND     | GND |
| 3.3V    | 3.3V (可选, 如板子已供电则不接) |

### 命令行编译 (需手动配置工具链)

```bash
mkdir build && cd build
cmake .. -G Ninja -DCMAKE_BUILD_TYPE=Debug
ninja
```

## 串口命令 (115200 8N1)

| 命令 | 说明 |
|------|------|
| `HELP` | 显示帮助 |
| `INFO` | 传感器信息 |
| `CONT` | 连续测量模式 (每 500ms 输出距离) |
| `STOP` | 停止连续模式 |
| `AIR` | 进入空气光速测量模式 |
| `MEAS <mm>` | 在已知距离 `<mm>` 处采集数据点 |
| `CALC` | 线性回归计算光速 |
| `CLEAR` | 清空已采集数据 |
| `MEDIUM` | 进入介质折射率测量模式 |
| `REF` | 采集空气参考值 |
| `MAT <mm>` | 放入厚度 `<mm>` 的介质并测量 |
| `AVG <n>` | 设置每次测量的平均次数 (默认 10) |

## Python 实时监控 (推荐)

```bash
pip install pyserial numpy matplotlib

# 实时监控 (自动检测串口, 打开实时图表)
python tools/monitor.py

# 指定串口 + 自动启动连续测量
python tools/monitor.py --port COM3 --cont

# 空气光速测量引导流程
python tools/monitor.py --port COM3 --air
```

实时监控功能:
- 左图: 往返时间 vs 距离 散点图 + 线性回归拟合线 (实时计算光速)
- 右图: 连续测量实时波形
- 终端: 实时显示所有串口数据, 可输入命令控制 STM32
- 输入 `save` 保存数据, `clear` 清空, `quit` 退出

## Python 数据分析 (离线)

```bash
# 交互模式
python tools/analyze.py --port COM3

# 空气光速测量
python tools/analyze.py --port COM3 --air

# 介质折射率测量
python tools/analyze.py --port COM3 --medium

# 分析已有 CSV 数据
python tools/analyze.py --plot air_data_20260101_120000.csv
```

## 测量步骤

### 空气中光速

1. 将 VL53L0X 固定，前方放置反射板 (白纸或漫反射面)
2. 用直尺/千分尺测量传感器到反射板的距离
3. 依次在不同距离 (如 50, 100, 150, 200, 250, 300 mm) 采集数据
4. 执行 `CALC` 得到光速测量值和误差
5. Python 脚本自动绘制拟合图和残差图

### 介质折射率

1. 先在空气路径下执行 `REF` 采集参考值
2. 在光路中放入已知厚度的介质 (水槽、玻璃块等)
3. 执行 `MAT <厚度>` 测量并计算折射率
4. 可测量的介质：水 (n≈1.33)、石蜡油 (n≈1.47)、亚克力 (n≈1.49) 等

## 参考数据

| 介质 | 折射率 (理论) | 介质 | 折射率 (理论) |
|------|-------------|------|-------------|
| 空气 | 1.0003 | 水 | 1.333 |
| 石蜡油 | 1.473 | 亚克力 | 1.48 |
| 冕牌玻璃 | 1.52 | 火石玻璃 | 1.62 |

真空光速 $c_0 = 299{,}792{,}458$ m/s

## 注意事项

- 介质应紧贴传感器放置，避免表面反射干扰
- 每次测量取多次平均 (`AVG` 命令设置) 以降低噪声
- 传感器量程 2m，建议在 30mm~500mm 范围内测量
- I2C 引脚必须有上拉电阻，否则通信失败
- 软件 I2C 速率约 100kHz，适合 VL53L0X 的通信需求

## 参考

- [PhysicsOpenLab - Light Speed Measure with ToF Sensor](https://physicsopenlab.org/2018/09/21/light-speed-measure-with-a-time-of-flight-tof-sensor/)
- ST VL53L0X Datasheet (UM2139)
