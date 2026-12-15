"""EasyScript DAP 协议冒烟测试。

用法：
    python dap/test_dap.py [--exe <esc 可执行文件>]

退出码 0 表示全通，1 表示有断言失败，2 表示启动失败。
依赖仅标准库，Windows / Linux / macOS 通用。
"""

import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PROG = os.path.join(HERE, "sample.esc")

if os.name == "nt":
    DEFAULT_EXE = os.path.join(ROOT, "esc", "esc.exe")
else:
    DEFAULT_EXE = os.path.join(ROOT, "esc", "esc")

fails = []
checks = [0]


def ok(name, cond, detail=""):
    checks[0] += 1
    if cond:
        print("  PASS %s" % name)
    else:
        print("  FAIL %s %s" % (name, detail))
        fails.append(name)


class Dap:
    def __init__(self, exe):
        self.p = subprocess.Popen(
            [exe, "--dap"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
        )
        self.seq = 1
        self.inbox = []

    def send(self, command, arguments=None):
        msg = {"seq": self.seq, "type": "request", "command": command}
        if arguments is not None:
            msg["arguments"] = arguments
        self.seq += 1
        body = json.dumps(msg).encode()
        self.p.stdin.write(
            b"Content-Length: " + str(len(body)).encode() + b"\r\n\r\n" + body
        )
        self.p.stdin.flush()

    def read(self):
        line = b""
        length = None
        while True:
            c = self.p.stdout.read(1)
            if not c:
                return None
            if c == b"\n":
                s = line.rstrip(b"\r")
                line = b""
                if s == b"":
                    break
                if s.lower().startswith(b"content-length:"):
                    length = int(s.split(b":")[1])
                continue
            line += c
        if length is None:
            return {}
        body = b""
        while len(body) < length:
            chunk = self.p.stdout.read(length - len(body))
            if not chunk:
                return None
            body += chunk
        return json.loads(body.decode())

    def wait(self, target, maxn=40):
        """等到 response.command==target 或 event==target，返回该消息。"""
        for _ in range(maxn):
            m = self.read()
            if m is None:
                return None
            self.inbox.append(m)
            if m.get("type") == "response" and m.get("command") == target:
                return m
            if m.get("type") == "event" and m.get("event") == target:
                return m
        return None

    def drain_until(self, event, maxn=60):
        for _ in range(maxn):
            m = self.read()
            if m is None:
                return None
            self.inbox.append(m)
            if m.get("type") == "event" and m.get("event") == event:
                return m
        return None


def main():
    exe = DEFAULT_EXE
    args = sys.argv[1:]
    if args and args[0] == "--exe" and len(args) > 1:
        exe = args[1]

    if not os.path.isfile(exe):
        print("找不到解释器: %s" % exe)
        return 2
    if not os.path.isfile(PROG):
        print("找不到示例脚本: %s" % PROG)
        return 2

    print("=== DAP 冒烟: %s ===" % exe)
    d = Dap(exe)

    d.send("initialize", {
        "clientID": "esc-test",
        "adapterID": "esc",
        "linesStartAt1": True,
        "columnsStartAt1": True,
    })
    r = d.wait("initialize")
    ok("initialize 响应", r is not None and r.get("success") is True, str(r))
    caps = (r or {}).get("body", {})
    ok("声明 supportsConfigurationDoneRequest", caps.get("supportsConfigurationDoneRequest") is True, str(caps))
    ok("声明 supportsEvaluateForHovers", caps.get("supportsEvaluateForHovers") is True, str(caps))

    d.send("launch", {"program": PROG})
    r = d.wait("initialized")
    ok("launch 后收到 initialized 事件", r is not None, str(r))

    d.send("setBreakpoints", {
        "source": {"path": PROG},
        "breakpoints": [{"line": 5}],
    })
    r = d.wait("setBreakpoints")
    bps = ((r or {}).get("body") or {}).get("breakpoints") or []
    ok("断点回 verified", bool(bps) and bps[0].get("verified") is True, str(bps))
    ok("断点回实际行号 5", bool(bps) and bps[0].get("line") == 5, str(bps))

    d.send("configurationDone")
    r = d.wait("configurationDone")
    ok("configurationDone 成功", r is not None and r.get("success") is True, str(r))

    r = d.drain_until("stopped")
    ok("命中第一个断点", r is not None and (r.get("body") or {}).get("reason") == "breakpoint", str(r))

    d.send("threads")
    r = d.wait("threads")
    threads = ((r or {}).get("body") or {}).get("threads") or []
    ok("threads 有 1 个线程", len(threads) == 1, str(threads))

    d.send("stackTrace", {"threadId": 1})
    r = d.wait("stackTrace")
    frames = ((r or {}).get("body") or {}).get("stackFrames") or []
    ok("stackTrace 有帧", len(frames) >= 1, str(frames))
    ok("最内层帧在函数 add", bool(frames) and frames[0].get("name") == "add", str(frames[:2]))
    ok("最内层帧行号 5", bool(frames) and frames[0].get("line") == 5, str(frames[:2]))

    d.send("scopes", {"frameId": 0})
    r = d.wait("scopes")
    scopes = ((r or {}).get("body") or {}).get("scopes") or []
    ok("scopes 返回作用域", len(scopes) >= 1, str(scopes))

    ref = scopes[0].get("variablesReference") if scopes else 1
    d.send("variables", {"variablesReference": ref})
    r = d.wait("variables")
    vs = ((r or {}).get("body") or {}).get("variables") or []
    got = {(v.get("name"), v.get("value")) for v in vs}
    ok("variables 含 a=1", ("a", "1") in got, str(vs))
    ok("variables 含 b=1", ("b", "1") in got, str(vs))

    d.send("evaluate", {"expression": "a + b", "frameId": 0})
    r = d.wait("evaluate")
    ok("evaluate a+b == 2", ((r or {}).get("body") or {}).get("result") == "2", str(r))

    # 连续 continue，收完两次断点与结束事件
    stopped, exited, terminated = 0, None, False
    d.send("continue", {"threadId": 1})
    for _ in range(80):
        m = d.read()
        if m is None:
            break
        if m.get("type") == "event" and m.get("event") == "stopped":
            stopped += 1
            d.send("continue", {"threadId": 1})
            continue
        if m.get("type") == "event" and m.get("event") == "exited":
            exited = (m.get("body") or {}).get("exitCode")
            continue
        if m.get("type") == "event" and m.get("event") == "terminated":
            terminated = True
            break
    ok("continue 后继续命中断点（共 3 次）", stopped >= 2, "额外命中 %d 次" % stopped)
    ok("结束时收到 exited 且 exitCode==0", exited == 0, str(exited))
    ok("收到 terminated 事件", terminated)

    rc = d.p.wait(timeout=10)
    ok("解释器进程正常退出", rc == 0, str(rc))

    try:
        d.p.stdin.close()
    except Exception:
        pass

    print("=== %d 项检查，失败 %d 项 ===" % (checks[0], len(fails)))
    if fails:
        print("失败项: " + ", ".join(fails))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
