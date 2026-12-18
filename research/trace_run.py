"""Usage: trace_run.py <pid | spawn> <out> <seconds> <script.js> [more.js ...] [-- program args...]"""
import sys, time, frida

argv = sys.argv[1:]
spawn_args = None
if "--" in argv:
    i = argv.index("--")
    spawn_args = argv[i + 1:]
    argv = argv[:i]
target, out_path, seconds, scripts = argv[0], argv[1], float(argv[2]), argv[3:]
out = open(out_path, "w", encoding="utf-8")


def on_message(msg, data):
    if msg["type"] == "send":
        out.write(str(msg["payload"]) + "\n")
    else:
        out.write("SCRIPT ERROR: " + str(msg.get("description")) + "\n" + str(msg.get("stack", "")) + "\n")
    out.flush()


if target == "spawn":
    pid = frida.spawn(spawn_args)
else:
    pid = int(target)
session = frida.attach(pid)
loaded = []
for sp in scripts:
    s = session.create_script(open(sp, encoding="utf-8").read())
    s.on("message", on_message)
    s.load()
    loaded.append(s)
out.write("attached to %d\n" % pid)
out.flush()
if target == "spawn":
    frida.resume(pid)
end = time.time() + seconds
detached = []
session.on("detached", lambda reason, crash=None: detached.append(reason))
while time.time() < end and not detached:
    time.sleep(0.2)
if detached:
    out.write("DETACHED: %s\n" % detached[0])
else:
    try:
        for s in loaded:
            s.unload()
        session.detach()
    except Exception as e:
        out.write("detach error %s\n" % e)
    if target == "spawn":
        try:
            frida.kill(pid)
        except Exception:
            pass
out.close()
