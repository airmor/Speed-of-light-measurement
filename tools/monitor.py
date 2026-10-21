#!/usr/bin/env python3
"""
光速测量实验 — 实时数据监控

功能:
  - 实时显示串口数据 (距离, 往返时间, 单程时间)
  - 实时绘制 距离-时间 散点图 + 线性回归拟合线
  - 终端可输入命令控制 STM32 (CONT, MEAS, CALC 等)
  - 自动保存数据到 CSV

用法:
  python monitor.py                    # 自动检测串口
  python monitor.py --port COM3        # 指定串口
  python monitor.py --port COM3 --cont # 自动启动连续测量
  python monitor.py --port COM3 --air  # 空气光速测量引导流程

依赖: pyserial, numpy, matplotlib
  pip install pyserial numpy matplotlib
"""
import serial
import sys
import os
import time
import csv
import re
import argparse
import threading
from datetime import datetime
from collections import deque

import numpy as np
import matplotlib
import matplotlib.pyplot as plt
from matplotlib.animation import FuncAnimation

# ============================================================
#  常量
# ============================================================

C_VACUUM = 299792458.0       # m/s
C_MM_PS  = 0.299792458       # mm/ps
BAUDRATE = 115200

# ============================================================
#  串口监控
# ============================================================

class SerialMonitor:
    """串口数据读取与解析 (后台线程)"""

    def __init__(self, port, baudrate=BAUDRATE):
        self.ser = serial.Serial(port, baudrate, timeout=0.1)
        time.sleep(0.5)  # 等待复位

        self.lock = threading.Lock()

        # 数据存储
        self.data_points = []       # 空气模式: (known_mm, sensor_mm, time_ps)
        self.cont_data = deque(maxlen=200)  # 连续模式: (dist, time_ps, timestamp)
        self.latest = None          # 最新一条测量
        self.ref_time = None        # 空气参考往返时间
        self.medium_results = []    # 介质测量结果

        # 日志
        self.log_lines = []
        self.running = True
        self.connected = True

        # 后台线程
        self._thread = threading.Thread(target=self._read_loop, daemon=True)
        self._thread.start()

    def close(self):
        self.running = False
        time.sleep(0.1)
        self.ser.close()

    def send(self, cmd):
        """发送命令到 STM32"""
        with self.lock:
            self.ser.write((cmd + '\r\n').encode())
        print(f"  >>> {cmd}")

    def _read_loop(self):
        """后台读取串口数据"""
        buf = ""
        while self.running:
            try:
                if self.ser.in_waiting:
                    data = self.ser.read(self.ser.in_waiting).decode(errors='replace')
                    buf += data
                    while '\n' in buf:
                        line, buf = buf.split('\n', 1)
                        line = line.strip('\r')
                        if line:
                            self._parse_line(line)
                else:
                    time.sleep(0.01)
            except Exception as e:
                print(f"  [串口错误] {e}")
                self.connected = False
                break

    def _parse_line(self, line):
        """解析一行串口数据"""
        ts = datetime.now().strftime("%H:%M:%S.%f")[:-3]

        # 记录日志
        self.log_lines.append(f"[{ts}] {line}")

        # 打印到终端
        print(f"[{ts}] {line}")

        # 解析不同类型的数据
        if line.startswith("DATA,"):
            # DATA,known_mm,sensor_mm,roundtrip_ps,oneway_ps
            parts = line.split(',')
            if len(parts) >= 4:
                known = int(parts[1])
                sensor = int(parts[2])
                time_ps = int(parts[3])
                with self.lock:
                    self.data_points.append((known, sensor, time_ps))
                    self.latest = ('DATA', known, sensor, time_ps)

        elif line.startswith("CONT,") and "ERR" not in line:
            # CONT,dist_mm,roundtrip_ps,oneway_ps
            parts = line.split(',')
            if len(parts) >= 3:
                dist = int(parts[1])
                time_ps = int(parts[2])
                with self.lock:
                    self.cont_data.append((dist, time_ps, time.time()))
                    self.latest = ('CONT', dist, time_ps)

        elif line.startswith("REF,"):
            # REF,dist_mm,roundtrip_ps,oneway_ps
            parts = line.split(',')
            if len(parts) >= 3:
                dist = int(parts[1])
                time_ps = int(parts[2])
                with self.lock:
                    self.ref_time = time_ps
                    self.latest = ('REF', dist, time_ps)

        elif line.startswith("RESULT_MED,"):
            # RESULT_MED,thickness,t_ref_ps,t_med_ps,n,c_medium
            parts = line.split(',')
            if len(parts) >= 6:
                with self.lock:
                    self.medium_results.append({
                        'thickness': int(parts[1]),
                        't_ref_ps':  int(parts[2]),
                        't_med_ps':  int(parts[3]),
                        'n':         float(parts[4]),
                        'c_medium':  float(parts[5]),
                    })

        elif line.startswith("RESULT_AIR,"):
            # RESULT_AIR,slope,intercept,c_measured,error_pct
            parts = line.split(',')
            if len(parts) >= 5:
                with self.lock:
                    self.latest = ('RESULT_AIR',
                                   float(parts[1]),  # slope
                                   float(parts[3]),  # c_measured
                                   float(parts[4]))  # error_pct

    def get_state(self):
        """获取当前状态 (线程安全)"""
        with self.lock:
            return {
                'data_points': list(self.data_points),
                'cont_data':   list(self.cont_data),
                'latest':      self.latest,
                'ref_time':    self.ref_time,
                'medium_results': list(self.medium_results),
            }

    def clear_data(self):
        with self.lock:
            self.data_points.clear()
            self.cont_data.clear()


# ============================================================
#  线性回归
# ============================================================

def linear_regression(x, y):
    x = np.array(x, dtype=float)
    y = np.array(y, dtype=float)
    n = len(x)
    if n < 2:
        return 0, 0, 0
    sum_x  = np.sum(x)
    sum_y  = np.sum(y)
    sum_xy = np.sum(x * y)
    sum_x2 = np.sum(x * x)
    denom = n * sum_x2 - sum_x * sum_x
    if abs(denom) < 1e-10:
        return 0, 0, 0
    slope     = (n * sum_xy - sum_x * sum_y) / denom
    intercept = (sum_y - slope * sum_x) / n
    y_pred = slope * x + intercept
    ss_res = np.sum((y - y_pred) ** 2)
    ss_tot = np.sum((y - np.mean(y)) ** 2)
    r2 = 1 - ss_res / ss_tot if ss_tot > 0 else 0
    return slope, intercept, r2


# ============================================================
#  实时绘图
# ============================================================

class LivePlot:
    """实时绘制的 距离-时间 图"""

    def __init__(self, monitor):
        self.monitor = monitor

        plt.style.use('seaborn-v0_8-whitegrid' if 'seaborn-v0_8-whitegrid' in plt.style.available else 'default')
        self.fig, (self.ax1, self.ax2) = plt.subplots(1, 2, figsize=(14, 6))
        self.fig.suptitle('光速测量实验 — 实时数据', fontsize=14, fontweight='bold')
        self.fig.canvas.manager.set_window_title('光速测量实时监控')

        # 状态文本
        self.info_text = ""

        # 动画
        self.anim = FuncAnimation(self.fig, self._update, interval=200,
                                  cache_frame_data=False, blit=False)

    def _update(self, frame):
        """动画回调: 更新图表"""
        state = self.monitor.get_state()
        data_points = state['data_points']
        cont_data = state['cont_data']
        latest = state['latest']

        # ---- 左图: 距离 vs 往返时间 (空气光速测量) ----
        self.ax1.clear()

        if data_points:
            known  = [d[0] for d in data_points]
            times  = [d[2] for d in data_points]
            self.ax1.scatter(known, times, color='steelblue', s=80,
                             zorder=5, label='测量数据')

            # 线性回归
            if len(data_points) >= 2:
                slope, intercept, r2 = linear_regression(known, times)
                if slope > 0:
                    c_measured = 2e9 / slope  # m/s
                    x_fit = np.linspace(min(known) - 10, max(known) + 10, 100)
                    y_fit = slope * x_fit + intercept
                    self.ax1.plot(x_fit, y_fit, 'r--', linewidth=2,
                                  label=f'拟合: t={slope:.4f}d{intercept:+.1f}')
                    err = (c_measured - C_VACUUM) / C_VACUUM * 100
                    self.info_text = (f"c = {c_measured:.2f} m/s  "
                                       f"(误差: {err:.4f}%, R²={r2:.6f})")

            # 理论线
            x_min, x_max = min(known) - 10, max(known) + 10
            x_theory = np.linspace(x_min, x_max, 100)
            self.ax1.plot(x_theory, 2 * x_theory / C_MM_PS, 'g:',
                          linewidth=1, alpha=0.5, label='理论: t=2d/c₀')

        self.ax1.set_xlabel('已知距离 d (mm)', fontsize=11)
        self.ax1.set_ylabel('往返时间 t (ps)', fontsize=11)
        self.ax1.set_title('空气光速测量', fontsize=12)
        self.ax1.legend(fontsize=9, loc='upper left')
        if self.info_text:
            self.ax1.text(0.02, 0.98, self.info_text, transform=self.ax1.transAxes,
                          fontsize=9, verticalalignment='top',
                          bbox=dict(boxstyle='round', facecolor='wheat', alpha=0.8))

        # ---- 右图: 连续测量实时波形 ----
        self.ax2.clear()

        if cont_data:
            times_stamp = [d[2] for d in cont_data]
            dists  = [d[0] for d in cont_data]
            times_ps = [d[1] for d in cont_data]

            # 距离波形
            t0 = times_stamp[0]
            t_rel = [t - t0 for t in times_stamp]
            self.ax2.plot(t_rel, dists, color='steelblue', linewidth=1.5,
                          label='距离 (mm)')
            self.ax2.set_xlabel('时间 (s)', fontsize=11)
            self.ax2.set_ylabel('距离 (mm) / 往返时间 (ps)', fontsize=11)
            self.ax2.set_title('连续测量实时波形', fontsize=12)
            self.ax2.legend(fontsize=9, loc='upper right')

            # 在右下角显示最新值
            if latest and latest[0] == 'CONT':
                _, dist, time_ps = latest
                self.ax2.text(0.02, 0.98,
                              f'最新:\n  距离: {dist} mm\n  往返: {time_ps} ps\n  单程: {time_ps//2} ps',
                              transform=self.ax2.transAxes, fontsize=9,
                              verticalalignment='top',
                              bbox=dict(boxstyle='round', facecolor='lightyellow', alpha=0.8))
        else:
            self.ax2.set_title('连续测量实时波形 (发送 CONT 开始)', fontsize=12)
            self.ax2.set_xlabel('时间 (s)', fontsize=11)
            self.ax2.set_ylabel('距离 (mm)', fontsize=11)

            # 如果有空气测量数据但没有连续数据，显示最新测量
            if latest:
                info = f"最新测量:\n"
                if latest[0] == 'DATA':
                    _, known, sensor, time_ps = latest
                    info += f"  已知: {known} mm\n  传感器: {sensor} mm\n  往返: {time_ps} ps"
                elif latest[0] == 'REF':
                    _, dist, time_ps = latest
                    info += f"  参考: {dist} mm\n  往返: {time_ps} ps"
                self.ax2.text(0.5, 0.5, info, transform=self.ax2.transAxes,
                              fontsize=11, ha='center', va='center',
                              bbox=dict(boxstyle='round', facecolor='lightyellow', alpha=0.8))

        # 介质结果
        if state['medium_results']:
            r = state['medium_results'][-1]
            self.ax2.text(0.02, 0.02,
                          f"介质: n={r['n']:.4f}, v={r['c_medium']:.0f} m/s",
                          transform=self.ax2.transAxes, fontsize=9,
                          verticalalignment='bottom',
                          bbox=dict(boxstyle='round', facecolor='lightcoral', alpha=0.7))

        plt.tight_layout()

    def show(self):
        plt.show()


# ============================================================
#  用户输入线程
# ============================================================

def input_thread(monitor):
    """后台线程: 读取用户输入并发送到 STM32"""
    while monitor.running:
        try:
            cmd = input()
            if not cmd:
                continue
            cmd = cmd.strip()
            if cmd.lower() in ('quit', 'exit', 'q'):
                monitor.running = False
                break
            if cmd.lower() == 'save':
                save_data(monitor)
                continue
            if cmd.lower() == 'clear':
                monitor.clear_data()
                print("  [数据已清空]")
                continue
            monitor.send(cmd)
        except EOFError:
            break
        except KeyboardInterrupt:
            break


# ============================================================
#  数据保存
# ============================================================

def save_data(monitor):
    """保存数据到 CSV"""
    state = monitor.get_state()
    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")

    # 空气测量数据
    if state['data_points']:
        path = f"air_data_{timestamp}.csv"
        with open(path, 'w', newline='') as f:
            writer = csv.writer(f)
            writer.writerow(['known_distance_mm', 'sensor_distance_mm', 'roundtrip_time_ps'])
            for known, sensor, time_ps in state['data_points']:
                writer.writerow([known, sensor, time_ps])
        print(f"  [已保存] {path} ({len(state['data_points'])} 个数据点)")

    # 介质测量数据
    if state['medium_results']:
        path = f"medium_data_{timestamp}.csv"
        with open(path, 'w', newline='') as f:
            writer = csv.writer(f)
            writer.writerow(['thickness_mm', 't_ref_ps', 't_med_ps', 'n', 'c_medium_m_s'])
            for r in state['medium_results']:
                writer.writerow([r['thickness'], r['t_ref_ps'], r['t_med_ps'],
                                r['n'], r['c_medium']])
        print(f"  [已保存] {path} ({len(state['medium_results'])} 个结果)")

    if not state['data_points'] and not state['medium_results']:
        print("  [无数据可保存]")


# ============================================================
#  串口自动检测
# ============================================================

def auto_detect_port():
    from serial.tools import list_ports
    ports = list(list_ports.comports())
    if not ports:
        return None
    if len(ports) == 1:
        return ports[0].device
    print("  可用串口:")
    for i, p in enumerate(ports):
        print(f"    {i}: {p.device} — {p.description}")
    try:
        idx = int(input("  选择串口编号: "))
        return ports[idx].device
    except (ValueError, IndexError):
        return None


# ============================================================
#  引导流程
# ============================================================

def air_guide(monitor):
    """空气光速测量引导"""
    print("\n" + "=" * 50)
    print("  空气光速测量引导")
    print("=" * 50)
    print("  在不同距离放置反射板，输入已知距离。")
    print("  输入 0 结束采集，自动计算光速。\n")

    monitor.send("CLEAR")
    time.sleep(0.3)

    while True:
        try:
            inp = input("  已知距离 (mm, 0=结束): ").strip()
            if not inp or inp == '0':
                break
            known_mm = int(inp)
        except ValueError:
            print("  请输入数字")
            continue
        monitor.send(f"MEAS {known_mm}")
        time.sleep(1.5)  # 等待测量完成

    if len(monitor.get_state()['data_points']) >= 2:
        monitor.send("CALC")
        time.sleep(1.0)
    print("\n  测量完成! 输入 save 保存数据。")


# ============================================================
#  主程序
# ============================================================

def main():
    parser = argparse.ArgumentParser(description='光速测量实验 — 实时监控')
    parser.add_argument('--port', type=str, help='串口 (如 COM3, /dev/ttyUSB0)')
    parser.add_argument('--baud', type=int, default=BAUDRATE, help='波特率')
    parser.add_argument('--cont', action='store_true', help='启动时自动发送 CONT')
    parser.add_argument('--air', action='store_true', help='空气光速测量引导流程')
    args = parser.parse_args()

    # 连接串口
    port = args.port or auto_detect_port()
    if not port:
        print("错误: 未找到串口，请用 --port 指定")
        sys.exit(1)

    print(f"\n连接 {port} @ {args.baud} baud ...")
    try:
        monitor = SerialMonitor(port, args.baud)
    except Exception as e:
        print(f"连接失败: {e}")
        sys.exit(1)

    print("连接成功! 实时监控已启动。")
    print("-" * 50)
    print("命令:")
    print("  CONT          — 启动连续测量")
    print("  STOP          — 停止连续测量")
    print("  MEAS <mm>     — 采集数据点 (空气模式)")
    print("  CALC          — 计算光速")
    print("  CLEAR         — 清空数据")
    print("  REF           — 采集空气参考 (介质模式)")
    print("  MAT <mm>      — 测量介质 (介质模式)")
    print("  AVG <n>       — 设置平均次数")
    print("  save          — 保存数据到 CSV (本程序命令)")
    print("  clear         — 清空图表数据 (本程序命令)")
    print("  quit          — 退出")
    print("-" * 50)
    print("在下方输入命令，图表窗口实时显示数据:\n")

    # 启动用户输入线程
    input_t = threading.Thread(target=input_thread, args=(monitor,), daemon=True)
    input_t.start()

    # 自动启动连续测量
    if args.cont:
        time.sleep(0.5)
        monitor.send("CONT")

    # 空气测量引导
    if args.air:
        time.sleep(0.5)
        air_guide(monitor)

    # 启动实时绘图 (主线程)
    try:
        plot = LivePlot(monitor)
        plot.show()
    except KeyboardInterrupt:
        pass
    finally:
        monitor.running = False
        monitor.close()
        print("\n已断开连接。")


if __name__ == '__main__':
    main()
