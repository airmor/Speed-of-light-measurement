#!/usr/bin/env python3
"""
光速测量实验 — 数据采集与分析脚本

用法:
  python analyze.py                    # 交互模式
  python analyze.py --port COM3        # 指定串口
  python analyze.py --air              # 空气光速测量流程
  python analyze.py --medium           # 介质折射率测量流程
  python analyze.py --plot data.csv    # 分析已有数据

依赖: pyserial, numpy, matplotlib
  pip install pyserial numpy matplotlib
"""
import serial
import sys
import os
import time
import csv
import argparse
import threading
from datetime import datetime

import numpy as np
import matplotlib
matplotlib.use('TkAgg')  # 或 'Qt5Agg'
import matplotlib.pyplot as plt

# ============================================================
#  串口通信
# ============================================================

class ToFDevice:
    """STM32 + VL53L0X 串口通信封装"""

    def __init__(self, port, baudrate=115200, timeout=2.0):
        self.ser = serial.Serial(port, baudrate, timeout=timeout)
        time.sleep(0.5)  # 等待复位
        self._rxbuf = ""
        self._lock = threading.Lock()

    def close(self):
        self.ser.close()

    def send(self, cmd):
        """发送命令并读取所有响应行"""
        with self._lock:
            self.ser.reset_input_buffer()
            self.ser.write((cmd + '\r\n').encode())
            time.sleep(0.1)

            lines = []
            deadline = time.time() + 3.0
            while time.time() < deadline:
                if self.ser.in_waiting:
                    data = self.ser.read(self.ser.in_waiting).decode(errors='replace')
                    self._rxbuf += data
                    while '\n' in self._rxbuf:
                        line, self._rxbuf = self._rxbuf.split('\n', 1)
                        line = line.strip('\r')
                        if line:
                            lines.append(line)
                            # 检测响应结束
                            if any(k in line for k in
                                   ['OK', 'ERROR', 'DATA', 'RESULT', 'REF',
                                    'BUTTON', 'CONT', 'MEASURING', 'AIR_MODE',
                                    'MEDIUM_MODE', 'CONT_MODE']):
                                if 'MEASURING' not in line:
                                    return lines
                else:
                    time.sleep(0.01)
            return lines

    def send_raw(self, cmd):
        """发送命令，返回所有文本"""
        with self._lock:
            self.ser.reset_input_buffer()
            self.ser.write((cmd + '\r\n').encode())
            time.sleep(0.5)
            data = self.ser.read(self.ser.in_waiting).decode(errors='replace')
            return data

    def measure(self, known_mm):
        """在已知距离处采集一个数据点
        返回: (known_mm, sensor_mm, roundtrip_ps)
        """
        lines = self.send(f"MEAS {known_mm}")
        for line in lines:
            if line.startswith("DATA,"):
                parts = line.split(',')
                # DATA,known_mm,sensor_mm,roundtrip_ps,oneway_ps
                return int(parts[1]), int(parts[2]), int(parts[3])
        return None, None, None

    def calc_air(self):
        """计算空气中光速"""
        lines = self.send("CALC")
        for line in lines:
            if line.startswith("RESULT_AIR,"):
                parts = line.split(',')
                return {
                    'slope':     float(parts[1]),
                    'intercept': float(parts[2]),
                    'c_measured': float(parts[3]),
                    'error_pct': float(parts[4]),
                }
        return None

    def measure_ref(self):
        """采集空气参考值
        返回: (dist_mm, roundtrip_ps)
        """
        lines = self.send("REF")
        for line in lines:
            if line.startswith("REF,"):
                parts = line.split(',')
                # REF,dist_mm,roundtrip_ps,oneway_ps
                return int(parts[1]), int(parts[2])
        return None, None

    def measure_medium(self, thickness_mm):
        """测量介质并计算折射率"""
        lines = self.send(f"MAT {thickness_mm}")
        for line in lines:
            if line.startswith("RESULT_MED,"):
                parts = line.split(',')
                # RESULT_MED,thickness,t_ref_ps,t_med_ps,n,c_medium
                return {
                    'thickness':  int(parts[1]),
                    't_ref_ps':   int(parts[2]),
                    't_med_ps':   int(parts[3]),
                    'n':          float(parts[4]),
                    'c_medium':   float(parts[5]),
                }
        return None

    def clear(self):
        self.send("CLEAR")

    def set_avg(self, n):
        self.send(f"AVG {n}")

    def info(self):
        return self.send_raw("INFO")


# ============================================================
#  数据分析
# ============================================================

C_VACUUM = 299792458.0  # m/s

def linear_regression(x, y):
    """最小二乘线性回归: y = a*x + b"""
    x = np.array(x, dtype=float)
    y = np.array(y, dtype=float)
    n = len(x)
    sum_x  = np.sum(x)
    sum_y  = np.sum(y)
    sum_xy = np.sum(x * y)
    sum_x2 = np.sum(x * x)

    slope     = (n * sum_xy - sum_x * sum_y) / (n * sum_x2 - sum_x * sum_x)
    intercept = (sum_y - slope * sum_x) / n

    # R²
    y_pred = slope * x + intercept
    ss_res = np.sum((y - y_pred) ** 2)
    ss_tot = np.sum((y - np.mean(y)) ** 2)
    r_squared = 1 - ss_res / ss_tot if ss_tot > 0 else 0

    return slope, intercept, r_squared


def plot_air_measurement(data_points, result, save_path=None):
    """绘制空气光速测量结果: 距离 vs 往返时间"""
    known  = [d[0] for d in data_points]   # 距离 (mm)
    times  = [d[2] for d in data_points]   # 往返时间 (ps)

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14, 6))

    # 左图: 往返时间 vs 已知距离 (核心实验图)
    ax1.scatter(known, times, color='steelblue', s=80, zorder=5, label='测量数据')

    slope, intercept, r2 = linear_regression(known, times)
    x_fit = np.linspace(min(known) - 10, max(known) + 10, 100)
    y_fit = slope * x_fit + intercept
    ax1.plot(x_fit, y_fit, 'r--', linewidth=2,
             label=f'拟合: t={slope:.4f}d{intercept:+.1f}')

    # 理论线: t = 2d/c (c = 0.299792458 mm/ps)
    c_theory = 0.299792458  # mm/ps
    ax1.plot(x_fit, 2*x_fit/c_theory, 'g:', linewidth=1, alpha=0.5,
             label='理论: t=2d/c0')

    ax1.set_xlabel('已知距离 d (mm)', fontsize=12)
    ax1.set_ylabel('往返时间 t (ps)', fontsize=12)
    ax1.set_title('往返飞行时间 vs 距离', fontsize=14)
    ax1.legend(fontsize=10)
    ax1.grid(True, alpha=0.3)

    # 右图: 残差
    residuals = np.array(times) - (slope * np.array(known) + intercept)
    ax2.bar(known, residuals, width=5, color='coral', alpha=0.7)
    ax2.axhline(y=0, color='black', linewidth=0.5)
    ax2.set_xlabel('已知距离 (mm)', fontsize=12)
    ax2.set_ylabel('残差 (ps)', fontsize=12)
    ax2.set_title(f'残差图 (R²={r2:.6f})', fontsize=14)
    ax2.grid(True, alpha=0.3)

    if result:
        c_meas = result['c_measured']  # m/s
        fig.suptitle(f'空气中光速测量: c = {c_meas:.2f} m/s  '
                     f'(误差: {result["error_pct"]:.4f}%)',
                     fontsize=14, fontweight='bold')

    plt.tight_layout()
    if save_path:
        plt.savefig(save_path, dpi=150, bbox_inches='tight')
        print(f"图表已保存: {save_path}")
    plt.show()


def plot_medium_result(result, save_path=None):
    """绘制介质折射率测量结果"""
    fig, ax = plt.subplots(figsize=(8, 6))

    materials = ['空气\n(n=1.0003)', '测量介质']
    n_values = [1.0003, result['n']]
    colors = ['skyblue', 'coral']

    bars = ax.bar(materials, n_values, color=colors, width=0.5, edgecolor='black')
    ax.set_ylabel('折射率 n', fontsize=12)
    ax.set_title(f'介质折射率测量结果\n'
                 f'n = {result["n"]:.4f},  v = {result["c_medium"]:.2f} m/s',
                 fontsize=14)
    ax.grid(True, alpha=0.3, axis='y')

    for bar, n in zip(bars, n_values):
        ax.text(bar.get_x() + bar.get_width()/2, bar.get_height() + 0.01,
                f'{n:.4f}', ha='center', fontsize=12)

    plt.tight_layout()
    if save_path:
        plt.savefig(save_path, dpi=150, bbox_inches='tight')
        print(f"图表已保存: {save_path}")
    plt.show()


# ============================================================
#  实验流程
# ============================================================

def run_air_experiment(dev):
    """空气中光速测量流程"""
    print("\n" + "=" * 60)
    print("  空气中光速测量")
    print("=" * 60)

    dev.clear()
    data_points = []

    print("\n在不同距离处放置反射板，输入已知距离 (mm)。")
    print("输入 0 或空行结束采集。\n")

    while True:
        try:
            inp = input(f"  数据点 {len(data_points)+1} - 已知距离 (mm): ").strip()
            if not inp or inp == '0':
                break
            known_mm = int(inp)
        except ValueError:
            print("  请输入有效数字")
            continue

        print(f"  测量中 (已知距离 {known_mm} mm)...")
        known, sensor, time_ps = dev.measure(known_mm)
        if known is not None:
            data_points.append((known, sensor, time_ps))
            print(f"  ✓ 距离: {known} mm, 往返时间: {time_ps} ps, "
                  f"单程: {time_ps//2} ps")
        else:
            print("  ✗ 测量失败")

    if len(data_points) < 2:
        print("  数据点不足，至少需要 2 个")
        return

    # 计算
    print("\n计算结果...")
    result = dev.calc_air()
    if result:
        c_meas = result['c_measured']  # m/s
        print(f"\n  斜率 = {result['slope']:.6f} ps/mm (即 2/c)")
        print(f"  截距 = {result['intercept']:.4f} ps")
        print(f"  测量光速 c = {c_meas:.2f} m/s")
        print(f"  真空光速 c₀ = {C_VACUUM:.2f} m/s")
        print(f"  相对误差 = {result['error_pct']:.4f} %")

    # 保存数据
    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    csv_path = f"air_data_{timestamp}.csv"
    with open(csv_path, 'w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['known_distance_mm', 'sensor_distance_mm', 'roundtrip_time_ps'])
        for known, sensor, time_ps in data_points:
            writer.writerow([known, sensor, time_ps])
    print(f"\n  数据已保存: {csv_path}")

    # 绘图
    try:
        plot_air_measurement(data_points, result,
                             save_path=f"air_plot_{timestamp}.png")
    except Exception as e:
        print(f"  绘图失败: {e}")


def run_medium_experiment(dev):
    """介质折射率测量流程"""
    print("\n" + "=" * 60)
    print("  介质折射率测量")
    print("=" * 60)

    # 采集空气参考
    print("\n1. 请移除介质，确保光路中只有空气。")
    input("   准备好后按回车...")
    print("   测量空气参考值...")
    d_ref, t_ref = dev.measure_ref()
    if d_ref is None:
        print("   ✗ 参考测量失败")
        return
    print(f"   ✓ 空气参考: 距离 {d_ref} mm, 往返时间 {t_ref} ps")

    # 测量介质
    results = []
    while True:
        print("\n2. 请放入待测介质。")
        try:
            inp = input("   介质厚度 (mm, 输入0结束): ").strip()
            if not inp or inp == '0':
                break
            thickness = int(inp)
        except ValueError:
            print("   请输入有效数字")
            continue

        name = input("   介质名称 (如 水/玻璃/亚克力): ").strip() or "未知"
        print(f"   测量中 ({name}, 厚度 {thickness} mm)...")
        result = dev.measure_medium(thickness)
        if result:
            result['name'] = name
            results.append(result)
            print(f"   ✓ {name}: n = {result['n']:.4f}, "
                  f"v = {result['c_medium']:.2f} m/s, "
                  f"t_med = {result['t_med_ps']} ps")
        else:
            print("   ✗ 测量失败")

    if not results:
        print("  未获得有效测量结果")
        return

    # 保存数据
    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    csv_path = f"medium_data_{timestamp}.csv"
    with open(csv_path, 'w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['name', 'thickness_mm', 't_ref_ps', 't_med_ps',
                         'n_measured', 'c_medium_m_s'])
        for r in results:
            writer.writerow([r['name'], r['thickness'], r['t_ref_ps'],
                            r['t_med_ps'], r['n'], r['c_medium']])
    print(f"\n  数据已保存: {csv_path}")

    # 绘图
    try:
        for r in results:
            plot_medium_result(r,
                              save_path=f"medium_{r['name']}_{timestamp}.png")
    except Exception as e:
        print(f"  绘图失败: {e}")


def plot_from_csv(csv_path):
    """从 CSV 文件分析数据"""
    with open(csv_path, 'r') as f:
        reader = csv.reader(f)
        header = next(reader)
        rows = list(reader)

    if 'known_distance_mm' in header:
        # 空气测量数据: known_mm, sensor_mm, roundtrip_time_ps
        time_idx = header.index('roundtrip_time_ps') if 'roundtrip_time_ps' in header else 2
        data_points = [(int(r[0]), int(r[1]), int(r[time_idx])) for r in rows]
        # 回归: t = slope * d + intercept, slope = 2/c
        slope, intercept, r2 = linear_regression(
            [d[0] for d in data_points],
            [d[2] for d in data_points]
        )
        c_measured = 2e9 / slope  # m/s (slope in ps/mm, c = 2/slope mm/ps = 2e9/slope m/s)
        error_pct = (c_measured - C_VACUUM) / C_VACUUM * 100
        result = {
            'slope': slope,
            'intercept': intercept,
            'c_measured': c_measured,  # m/s
            'error_pct': error_pct,
        }
        print(f"  斜率: {slope:.6f} ps/mm, R²={r2:.6f}")
        print(f"  光速: {c_measured:.2f} m/s, 误差: {error_pct:.4f}%")
        plot_air_measurement(data_points, result)
    else:
        print(f"  无法识别 CSV 格式: {header}")


# ============================================================
#  主程序
# ============================================================

def auto_detect_port():
    """自动检测串口"""
    from serial.tools import list_ports
    ports = list(list_ports.comports())
    if not ports:
        return None
    if len(ports) == 1:
        return ports[0].device
    print("  可用串口:")
    for i, p in enumerate(ports):
        print(f"    {i}: {p.device} - {p.description}")
    try:
        idx = int(input("  选择串口编号: "))
        return ports[idx].device
    except (ValueError, IndexError):
        return None


def interactive_mode(dev):
    """交互模式"""
    print("\n" + "=" * 60)
    print("  光速测量实验 — 交互模式")
    print("=" * 60)
    print("  1: 空气光速测量")
    print("  2: 介质折射率测量")
    print("  3: 连续测量")
    print("  4: 传感器信息")
    print("  5: 设置平均次数")
    print("  0: 退出")

    while True:
        try:
            choice = input("\n  选择: ").strip()
        except (EOFError, KeyboardInterrupt):
            break

        if choice == '1':
            run_air_experiment(dev)
        elif choice == '2':
            run_medium_experiment(dev)
        elif choice == '3':
            print("  连续测量中 (Ctrl+C 停止)...")
            dev.send("CONT")
            try:
                while True:
                    if dev.ser.in_waiting:
                        data = dev.ser.read(dev.ser.in_waiting).decode(errors='replace')
                        print(data, end='')
                    time.sleep(0.01)
            except KeyboardInterrupt:
                dev.send("STOP")
                print("\n  已停止")
        elif choice == '4':
            print(dev.info())
        elif choice == '5':
            try:
                n = int(input("  平均次数 (1-100): "))
                dev.set_avg(n)
            except ValueError:
                print("  无效输入")
        elif choice == '0':
            break


def main():
    parser = argparse.ArgumentParser(description='光速测量实验数据分析')
    parser.add_argument('--port', type=str, help='串口设备 (如 COM3, /dev/ttyUSB0)')
    parser.add_argument('--baud', type=int, default=115200, help='波特率')
    parser.add_argument('--air', action='store_true', help='空气光速测量流程')
    parser.add_argument('--medium', action='store_true', help='介质折射率测量流程')
    parser.add_argument('--plot', type=str, help='分析已有 CSV 数据')
    args = parser.parse_args()

    # 分析已有数据
    if args.plot:
        plot_from_csv(args.plot)
        return

    # 连接设备
    port = args.port or auto_detect_port()
    if not port:
        print("错误: 未找到串口，请用 --port 指定")
        sys.exit(1)

    print(f"连接 {port} ...")
    try:
        dev = ToFDevice(port, args.baud)
    except Exception as e:
        print(f"连接失败: {e}")
        sys.exit(1)

    print("连接成功!")
    print(dev.info())

    try:
        if args.air:
            run_air_experiment(dev)
        elif args.medium:
            run_medium_experiment(dev)
        else:
            interactive_mode(dev)
    except KeyboardInterrupt:
        print("\n中断")
    finally:
        dev.close()
        print("已断开连接")


if __name__ == '__main__':
    main()
