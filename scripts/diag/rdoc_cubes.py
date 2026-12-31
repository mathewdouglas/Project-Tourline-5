# Run inside qrenderdoc: qrenderdoc.exe --python scripts\diag\rdoc_cubes.py
# RDOC_CAP, RDOC_OUT. Which cube maps a frame reads: per cube where in the frame it was written and the draws that read it
# (event, vertices, target size), about a minute for a race. With RDOC_SAVE=<folder> each cube's six faces go there as PNG,
# level RDOC_MIP (0). With RDOC_AT=<event>,<event>.. the target after each of these is saved there too.
import os, traceback
import renderdoc as rd

out = open(os.environ["RDOC_OUT"], "w")
def say(s): out.write(s + "\n"); out.flush()

def flat(acts, res):
    for a in acts:
        res.append(a)
        flat(a.children, res)
    return res

try:
    rd.InitialiseReplay(rd.GlobalEnvironment(), [])
    cf = rd.OpenCaptureFile(); cf.OpenFile(os.environ["RDOC_CAP"], "", None)
    r, ctrl = cf.OpenCapture(rd.ReplayOptions(), None)
    acts = {a.eventId: a for a in flat(ctrl.GetRootActions(), []) if a.flags & rd.ActionFlags.Drawcall}
    T = {t.resourceId: t for t in ctrl.GetTextures()}
    names = {x.resourceId: x.name for x in ctrl.GetResources()}
    say("%d draws" % len(acts))
    save = os.environ.get("RDOC_SAVE"); used = []
    for c, t in T.items():
        if not (t.cubemap or t.arraysize == 6): continue   # Vulkan's are not always marked
        u = ctrl.GetUsage(c)
        kind = lambda x: str(x.usage).split(".")[-1]
        l = [acts[x.eventId] for x in u if "Resource" in kind(x) and x.eventId in acts]
        if not l: continue
        used.append(c)
        say("cube %d '%s' %dx%d mips %d %s: read by %d draws" % (int(c), names.get(c, ""), t.width, t.height, t.mips, t.format.Name(), len(l)))
        say("   written: " + " ".join("%d:%s" % (x.eventId, kind(x)) for x in u if "Resource" not in kind(x))[:900])
        by = {}
        for a in l:
            o = T.get(a.outputs[0]) if len(a.outputs) else None
            by.setdefault("%d %dx%d" % (int(a.outputs[0]), o.width, o.height) if o else "-", []).append("%d:%d" % (a.eventId, a.numIndices))
        for k, v in by.items(): say("   into %s: %s" % (k, " ".join(v)))
    if save:
        for c in used:
            for f in range(6):
                s = rd.TextureSave(); s.resourceId = c; s.destType = rd.FileType.PNG; s.slice.sliceIndex = f; s.mip = int(os.environ.get("RDOC_MIP", "0"))
                s.alpha = rd.AlphaMapping.Discard
                ctrl.SaveTexture(s, os.path.join(save, "cube%d_%d.png" % (int(c), f)))
        for e in [int(x) for x in os.environ.get("RDOC_AT", "").split(",") if x]:
            ctrl.SetFrameEvent(e, False)
            s = rd.TextureSave(); s.resourceId = acts[e].outputs[0]; s.destType = rd.FileType.JPG; s.alpha = rd.AlphaMapping.Discard
            ctrl.SaveTexture(s, os.path.join(save, "at%d.jpg" % e)); say("at %d" % e)
    ctrl.Shutdown(); cf.Shutdown()
except Exception:
    say(traceback.format_exc())
finally:
    out.close(); rd.ShutdownReplay(); os._exit(0)
