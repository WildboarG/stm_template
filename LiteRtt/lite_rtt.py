import argparse
import ctypes
import os
import socket
import struct
import time
from collections import deque
from pyocd.core.helpers import ConnectHelper
from rich.console import Console
from rich.live import Live
from rich.panel import Panel
from rich.table import Table

MAGIC_STR = b"SEGGER RTT"
JUSTFLOAT_TAIL = b"\x00\x00\x80\x7f"


def enable_windows_high_res_timer():
    if os.name == "nt":
        try:
            ctypes.windll.winmm.timeBeginPeriod(1)
        except Exception:
            pass


def get_ahb_ap(target):
    if target.selected_core and getattr(target.selected_core, "ap", None):
        return target.selected_core.ap
    if target.aps:
        return next(iter(target.aps.values()))
    if hasattr(target.dp, "find_aps"):
        target.dp.find_aps()
        if target.aps:
            return next(iter(target.aps.values()))
    from pyocd.coresight.ap import AHB_AP
    ap = AHB_AP.create(target.dp, 0)
    ap.init()
    return ap


def find_segger_rtt_cb(ap, sram_start, sram_size):
    chunk_step = 0x5000
    overlap = 32
    addr = sram_start
    end_addr = sram_start + sram_size

    while addr < end_addr:
        read_len = min(chunk_step, end_addr - addr)
        try:
            mem = bytes(ap.read_memory_block8(addr, read_len))
        except Exception:
            break

        pos = 0
        while True:
            pos = mem.find(MAGIC_STR, pos)
            if pos == -1:
                break
            if pos + 48 <= len(mem):
                max_up = struct.unpack("<i", mem[pos + 16 : pos + 20])[0]
                buf_size = struct.unpack("<I", mem[pos + 32 : pos + 36])[0]
                if 1 <= max_up <= 16 and 128 <= buf_size <= 65536 and (buf_size & (buf_size - 1)) == 0:
                    return addr + pos, max_up
            pos += 1

        if addr + read_len >= end_addr:
            break
        addr += (read_len - overlap)
    return None, 0


def create_nonblocking_server(host, port):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(1)
    srv.setblocking(False)
    return srv


def manage_tcp_client(srv, conn, state_key_conn, state_key_addr, label, state, logs):
    is_new_client = False
    try:
        new_conn, addr = srv.accept()
        new_conn.setblocking(False)
        new_conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        if conn is not None:
            try:
                conn.close()
            except Exception:
                pass
        conn = new_conn
        client_str = f"{addr[0]}:{addr[1]}"
        state[state_key_conn] = True
        state[state_key_addr] = client_str
        logs.append(f"[bold green]{label}[/] VOFA+ 已接入: {client_str}")
        is_new_client = True
    except BlockingIOError:
        pass

    if conn is not None and not is_new_client:
        try:
            peek = conn.recv(1, socket.MSG_PEEK)
            if len(peek) == 0:
                raise ConnectionResetError("Peer closed")
            else:
                conn.recv(256)
        except BlockingIOError:
            pass
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError, OSError):
            logs.append(f"[yellow]{label}[/] VOFA+ 已断开，等待重新接入...")
            try:
                conn.close()
            except Exception:
                pass
            conn = None
            state[state_key_conn] = False
            state[state_key_addr] = ""

    return conn, is_new_client


def send_all_nonblocking(sock, data: bytes):
    view = memoryview(data)
    total = len(view)
    sent = 0
    while sent < total:
        try:
            n = sock.send(view[sent:])
            if n == 0:
                raise ConnectionResetError("Socket closed")
            sent += n
        except BlockingIOError:
            time.sleep(0.0005)


def build_i16_to_justfloat_converter(num_ch: int, scales: list[float]):
    in_fmt = f"<{num_ch}h"
    out_fmt = f"<{num_ch}f4s"
    frame_bytes = num_ch * 2
    inv_scales = [1.0 / s for s in scales]

    def convert(raw_bytes: bytes | bytearray) -> bytearray:
        out = bytearray()
        pack_into = struct.pack_into
        num_frames = len(raw_bytes) // frame_bytes
        out_frame_size = num_ch * 4 + 4
        out.extend(b"\x00" * (num_frames * out_frame_size))

        offset_out = 0
        for vals in struct.iter_unpack(in_fmt, raw_bytes):
            scaled = [vals[i] * inv_scales[i] for i in range(num_ch)]
            pack_into(out_fmt, out, offset_out, *scaled, JUSTFLOAT_TAIL)
            offset_out += out_frame_size
        return out

    return convert


def build_dashboard(state: dict, logs: deque) -> Panel:
    table = Table(show_header=True, header_style="bold cyan", expand=True, box=None, padding=(0, 1))
    table.add_column("监控维度", style="bold white", width=16)
    table.add_column("实时状态 / 数值", ratio=1)

    swd_ok = state["swd_connected"]
    swd_badge = f"[bold green]● 已锁定[/] @ 0x{state['cb_addr']:08X} ({state['num_ch']} 通道 | {state['freq_mhz']:.1f} MHz)" if swd_ok else "[bold yellow]○ 扫描连接中...[/]"
    table.add_row("SWD 调试总线", swd_badge)

    wave_tcp = f"[bold green]● 已连接[/] ({state['wave_addr']})" if state["wave_conn"] else f"[dim]○ 等待 JustFloat 连接 (端口 {state['wave_port']})[/]"
    table.add_row("波形通道 (Ch1)", wave_tcp)

    log_tcp = f"[bold green]● 已连接[/] ({state['log_addr']})" if state["log_conn"] else f"[dim]○ 等待 RawData 连接 (端口 {state['log_port']})[/]"
    table.add_row("日志通道 (Ch0)", log_tcp)

    table.add_row("波形编码模式", f"[cyan]{state['mode_desc']}[/]")

    kb_s = state["kb_s"]
    rate_color = "bold green" if kb_s > 0 else "dim"
    peak_str = f"  [dim](峰值: {state['peak_kb_s']:.2f} KB/s | 波形累计: {state['total_kb']:.1f} KB | 日志: {state['log_bytes']} B)[/]"
    table.add_row("SWD 实际吞吐", f"[{rate_color}]{kb_s:.2f} KB/s[/]{peak_str}")

    buf_size = state["buf_size"]
    peak_backlog = state["peak_backlog"]
    if buf_size > 0:
        pct = min(100.0, (peak_backlog / buf_size) * 100.0)
        bar_len = 20
        filled = int((pct / 100.0) * bar_len)
        bar_color = "green" if pct < 50 else ("yellow" if pct < 85 else "bold red")
        bar = f"[{bar_color}]{'█' * filled}{'░' * (bar_len - filled)}[/]"
        ptr_info = f"{bar} {pct:4.1f}% ({peak_backlog}/{buf_size} B)  [dim]Wr={state['wr']} Rd={state['rd']}[/]"
    else:
        ptr_info = "[dim]等待获取控制块参数...[/]"
    table.add_row("波形缓冲水位", ptr_info)

    log_text = "\n".join(logs) if logs else "[dim]暂无事件[/]"
    table.add_row("最近系统事件", log_text)

    return Panel(
        table,
        title="[bold cyan]LiteRTT 双通道分流监控台 (波形 JustFloat + 日志 RawData)[/]",
        subtitle="[dim]按 Ctrl+C 安全退出并释放芯片[/]",
        border_style="cyan",
    )


def main():
    parser = argparse.ArgumentParser(description="LiteRTT 双通道 SWD-to-TCP 桥接工具 (波形 + 日志独立分流)")

    mode_group = parser.add_mutually_exclusive_group(required=True)
    mode_group.add_argument("-i", "--int16", type=int, metavar="CH", help="启用 int16 定点波形模式，指定通道数")
    mode_group.add_argument("-f", "--float32", type=int, metavar="CH", help="启用原生 JustFloat 浮点波形模式，指定通道数")

    parser.add_argument("-s", "--scales", type=str, default="1", help="定点模式各通道还原除数，逗号分隔")
    parser.add_argument("--freq", type=int, default=4000000, help="SWD 时钟频率 Hz (默认: 4000000)")
    parser.add_argument("--sram-start", type=lambda x: int(x, 0), default=0x20000000, help="SRAM 起始地址")
    parser.add_argument("--sram-size", type=lambda x: int(x, 0), default=0x10000, help="扫描 SRAM 大小")
    parser.add_argument("-p", "--port", type=int, default=9090, help="波形 JustFloat TCP 端口 (默认: 9090)")
    parser.add_argument("--log-port", type=int, default=9091, help="日志 RawData TCP 端口 (默认: 9091)")
    parser.add_argument("-b", "--batch", type=int, default=512, help="波形攒批读取阈值字节数 (默认: 512)")
    args = parser.parse_args()

    converter = None
    if args.int16 is not None:
        if args.int16 <= 0:
            parser.error("-i/--int16 通道数必须大于 0")
        ch = args.int16
        frame_size = ch * 2
        raw_scales = [float(x.strip()) for x in args.scales.split(",") if x.strip()]
        while len(raw_scales) < ch:
            raw_scales.append(1.0)
        scales = raw_scales[:ch]
        converter = build_i16_to_justfloat_converter(ch, scales)
        mode_desc = f"[定点 -i] int16 压缩 ({ch}通道, {frame_size}B/帧) -> 比例 {scales}"
    else:
        ch = args.float32
        if ch < 0:
            parser.error("-f/--float32 通道数不能为负数")
        frame_size = (ch * 4 + 4) if ch > 0 else 1
        mode_desc = f"[浮点 -f] 原生 JustFloat ({ch}通道, {frame_size}B/帧)" if ch > 0 else "[浮点 -f 0] 原始字节流透传"

    enable_windows_high_res_timer()
    srv_wave = create_nonblocking_server("127.0.0.1", args.port)
    srv_log = create_nonblocking_server("127.0.0.1", args.log_port)
    conn_wave = None
    conn_log = None

    logs = deque(maxlen=3)
    logs.append(f"[cyan]SYS[/] 波形端口:{args.port} (JustFloat) | 日志端口:{args.log_port} (RawData)")

    state = {
        "swd_connected": False,
        "cb_addr": 0,
        "num_ch": 0,
        "freq_mhz": args.freq / 1e6,
        "wave_conn": False,
        "wave_addr": "",
        "wave_port": args.port,
        "log_conn": False,
        "log_addr": "",
        "log_port": args.log_port,
        "mode_desc": mode_desc,
        "kb_s": 0.0,
        "peak_kb_s": 0.0,
        "total_kb": 0.0,
        "log_bytes": 0,
        "buf_size": 0,
        "peak_backlog": 0,
        "wr": 0,
        "rd": 0,
    }

    console = Console()
    last_ui_time = time.time()

    with Live(build_dashboard(state, logs), console=console, refresh_per_second=10, transient=False) as live:
        while True:
            session = None
            try:
                state["swd_connected"] = False
                conn_wave, _ = manage_tcp_client(srv_wave, conn_wave, "wave_conn", "wave_addr", "WAVE", state, logs)
                conn_log, _ = manage_tcp_client(srv_log, conn_log, "log_conn", "log_addr", "LOG ", state, logs)
                live.update(build_dashboard(state, logs))

                session = ConnectHelper.session_with_chosen_probe(
                    target_override="cortex_m",
                    frequency=args.freq,
                    blocking=False,
                    options={"halt_on_connect": False, "resume_on_disconnect": True},
                )
                if session is None:
                    time.sleep(0.4)
                    continue

                session.open()
                target = session.board.target
                target.resume()

                ap = get_ahb_ap(target)
                cb_addr, max_up = find_segger_rtt_cb(ap, args.sram_start, args.sram_size)
                if cb_addr is None:
                    logs.append("[yellow]SWD[/] 未扫描到 SEGGER RTT 控制块，重试中...")
                    live.update(build_dashboard(state, logs))
                    session.close()
                    time.sleep(1.0)
                    continue

                # 解析 Channel 0 (日志) 和 Channel 1 (波形，若只有1个通道则退化为Ch0)
                up0_addr = cb_addr + 24
                log_base = ap.read32(up0_addr + 4)
                log_size = ap.read32(up0_addr + 8)
                log_wr_addr = up0_addr + 12
                log_rd_addr = up0_addr + 16

                wave_idx = 1 if max_up >= 2 else 0
                wave_desc_addr = cb_addr + 24 + wave_idx * 24
                wave_base = ap.read32(wave_desc_addr + 4)
                wave_size = ap.read32(wave_desc_addr + 8)
                wave_wr_addr = wave_desc_addr + 12
                wave_rd_addr = wave_desc_addr + 16

                # 初始化对齐读写指针
                log_rd = ap.read32(log_wr_addr)
                ap.write32(log_rd_addr, log_rd)

                mcu_wr = ap.read32(wave_wr_addr)
                wave_rd = mcu_wr - (mcu_wr % frame_size)
                ap.write32(wave_rd_addr, wave_rd)

                state["swd_connected"] = True
                state["cb_addr"] = cb_addr
                state["num_ch"] = max_up
                state["buf_size"] = wave_size
                state["wr"] = mcu_wr
                state["rd"] = wave_rd
                state["peak_backlog"] = 0
                logs.append(f"[bold green]SWD[/] 已锁定控制块 0x{cb_addr:08X} (共 {max_up} 个上行通道)")
                live.update(build_dashboard(state, logs))

                last_stat_time = time.time()
                last_flush_time = time.time()
                last_log_poll = time.time()
                bytes_since_stat = 0

                while True:
                    conn_wave, is_new_wave = manage_tcp_client(srv_wave, conn_wave, "wave_conn", "wave_addr", "WAVE", state, logs)
                    conn_log, is_new_log = manage_tcp_client(srv_log, conn_log, "log_conn", "log_addr", "LOG ", state, logs)

                    if is_new_wave:
                        mcu_wr = ap.read32(wave_wr_addr)
                        wave_rd = mcu_wr - (mcu_wr % frame_size)
                        ap.write32(wave_rd_addr, wave_rd)
                        state["peak_backlog"] = 0
                        last_flush_time = time.time()

                    if is_new_log:
                        log_rd = ap.read32(log_wr_addr)
                        ap.write32(log_rd_addr, log_rd)

                    now = time.time()

                    # 1. 高速处理波形通道 (Channel 1)
                    mcu_wr = ap.read32(wave_wr_addr)
                    avail = (mcu_wr - wave_rd) if mcu_wr >= wave_rd else (wave_size - wave_rd + mcu_wr)
                    if avail > state["peak_backlog"]:
                        state["peak_backlog"] = avail

                    if avail >= args.batch or (avail > 0 and (now - last_flush_time) >= 0.015):
                        read_len = (avail // frame_size) * frame_size
                        if read_len > 0:
                            if conn_wave is not None:
                                first_chunk = min(read_len, wave_size - wave_rd)
                                payload = bytearray(ap.read_memory_block8(wave_base + wave_rd, first_chunk))
                                if first_chunk < read_len:
                                    payload.extend(ap.read_memory_block8(wave_base, read_len - first_chunk))

                                out_data = converter(payload) if converter is not None else payload
                                try:
                                    send_all_nonblocking(conn_wave, out_data)
                                    bytes_since_stat += read_len
                                except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
                                    logs.append("[yellow]WAVE[/] VOFA+ 已断开，等待重新接入...")
                                    try:
                                        conn_wave.close()
                                    except Exception:
                                        pass
                                    conn_wave = None
                                    state["wave_conn"] = False
                                    state["wave_addr"] = ""

                            wave_rd = (wave_rd + read_len) & (wave_size - 1)
                            ap.write32(wave_rd_addr, wave_rd)
                            last_flush_time = now

                    # 2. 轮询日志通道 (Channel 0，每 10ms 检查一次，避免占用过多 SWD 总线)
                    if max_up >= 2 and (now - last_log_poll) >= 0.01:
                        last_log_poll = now
                        log_wr = ap.read32(log_wr_addr)
                        log_avail = (log_wr - log_rd) if log_wr >= log_rd else (log_size - log_rd + log_wr)
                        if log_avail > 0:
                            if conn_log is not None:
                                first_l = min(log_avail, log_size - log_rd)
                                log_bytes = bytearray(ap.read_memory_block8(log_base + log_rd, first_l))
                                if first_l < log_avail:
                                    log_bytes.extend(ap.read_memory_block8(log_base, log_avail - first_l))
                                try:
                                    send_all_nonblocking(conn_log, log_bytes)
                                    bytes_since_stat += log_avail
                                    state["log_bytes"] += log_avail
                                except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
                                    logs.append("[yellow]LOG [/] 日志窗口已断开...")
                                    try:
                                        conn_log.close()
                                    except Exception:
                                        pass
                                    conn_log = None
                                    state["log_conn"] = False
                                    state["log_addr"] = ""

                            log_rd = (log_rd + log_avail) & (log_size - 1)
                            ap.write32(log_rd_addr, log_rd)
                    else:
                        time.sleep(0)

                    if now - last_stat_time >= 0.5:
                        dt = now - last_stat_time
                        kb_s = (bytes_since_stat / 1024.0) / dt
                        state["kb_s"] = kb_s
                        if kb_s > state["peak_kb_s"]:
                            state["peak_kb_s"] = kb_s
                        state["total_kb"] += bytes_since_stat / 1024.0
                        bytes_since_stat = 0
                        last_stat_time = now

                    if now - last_ui_time >= 0.1:
                        state["wr"] = mcu_wr
                        state["rd"] = wave_rd
                        live.update(build_dashboard(state, logs))
                        state["peak_backlog"] = 0
                        last_ui_time = now

            except KeyboardInterrupt:
                logs.append("[bold red]EXIT[/] 用户终止程序，已释放芯片")
                live.update(build_dashboard(state, logs))
                if session:
                    try:
                        session.board.target.resume()
                        session.close()
                    except Exception:
                        pass
                if conn_wave:
                    conn_wave.close()
                if conn_log:
                    conn_log.close()
                srv_wave.close()
                srv_log.close()
                break
            except Exception as e:
                state["swd_connected"] = False
                state["kb_s"] = 0.0
                state["peak_backlog"] = 0
                logs.append(f"[bold red]ERR[/] 总线中断 ({type(e).__name__})，2 秒后重连...")
                live.update(build_dashboard(state, logs))
                if session:
                    try:
                        session.close()
                    except Exception:
                        pass
                time.sleep(2.0)


if __name__ == "__main__":
    main()