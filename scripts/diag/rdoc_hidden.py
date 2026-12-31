# Run inside qrenderdoc: qrenderdoc.exe --python scripts\diag\rdoc_hidden.py
# RDOC_CAP, RDOC_OUT. How much of a frame is drawn and never seen: per output target the draws, how many of
# them left no sample at all, and the GPU time of those. What a draw wrote and a later one painted over is
# not in it. A draw counts as hidden only where a depth buffer is bound and the pixel shader writes something;
# the lines "off screen" are draws whose vertices all fell outside (no rasterised primitive), which no
# occlusion test could ever help with more than a frustum test could.
import os, traceback, collections
import renderdoc as rd

out = open(os.environ["RDOC_OUT"], "w")

def flat(acts, res):
    for a in acts:
        res.append(a)
        flat(a.children, res)
    return res

try:
    rd.InitialiseReplay(rd.GlobalEnvironment(), [])
    cf = rd.OpenCaptureFile(); cf.OpenFile(os.environ["RDOC_CAP"], "", None)
    r, ctrl = cf.OpenCapture(rd.ReplayOptions(), None)
    acts = [a for a in flat(ctrl.GetRootActions(), []) if a.flags & rd.ActionFlags.Drawcall]
    C = rd.GPUCounter
    want = [C.EventGPUDuration, C.SamplesPassed, C.RasterizedPrimitives, C.VSInvocations, C.PSInvocations]
    have = set(ctrl.EnumerateCounters())
    want = [c for c in want if c in have]
    val = collections.defaultdict(dict)
    desc = {c: ctrl.DescribeCounter(c) for c in want}
    for c in ctrl.FetchCounters(want):
        d = desc[c.counter]
        val[c.eventId][c.counter] = c.value.d if d.resultType == rd.CompType.Float else c.value.u64
    tex = {int(t.resourceId): "%dx%d" % (t.width, t.height) for t in ctrl.GetTextures()}
    rows = collections.OrderedDict()
    for a in acts:
        v = val.get(a.eventId)
        if not v: continue
        o = int(a.outputs[0]) if len(a.outputs) and a.outputs[0] != rd.ResourceId.Null() else 0
        d = int(a.depthOut) if a.depthOut != rd.ResourceId.Null() else 0
        w = rows.setdefault((o, d), [0] * 10)
        t = v.get(C.EventGPUDuration, 0.0) * 1000.0
        n = 1; vs = v.get(C.VSInvocations, 0)
        w[0] += n; w[1] += t; w[2] += vs
        if v.get(C.SamplesPassed, 1) == 0:
            if v.get(C.RasterizedPrimitives, 1) == 0: w[3] += n; w[4] += t; w[5] += vs
            else: w[6] += n; w[7] += t; w[8] += vs
    out.write("%-34s %6s %8s %9s | %-26s | %-26s\n" % ("target", "draws", "ms", "vertices", "off screen: draws ms vert", "hidden: draws ms vert"))
    tot = [0] * 10
    for (o, d), w in sorted(rows.items(), key=lambda x: -x[1][0]):
        out.write("%-34s %6d %8.3f %9d | %6d %8.3f %9d | %6d %8.3f %9d\n" % (
            "rt %d %s d %d" % (o, tex.get(o) or tex.get(d) or "", d), w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8]))
        tot = [x + y for x, y in zip(tot, w)]
    out.write("%-34s %6d %8.3f %9d | %6d %8.3f %9d | %6d %8.3f %9d\n" % (("all",) + tuple(tot[:9])))
    ctrl.Shutdown(); cf.Shutdown()
except Exception:
    out.write(traceback.format_exc())
finally:
    out.close(); rd.ShutdownReplay(); os._exit(0)
