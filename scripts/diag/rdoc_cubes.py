# Run inside qrenderdoc: qrenderdoc.exe --python scripts\diag\rdoc_cubes.py
# RDOC_CAP, RDOC_OUT. Which cube maps a frame reads: per cube the draws that read it (event, vertices, pixel shader,
# target size, samples passed), and where in the frame the cube was written. With RDOC_SAVE=<folder> each cube's six
# faces go there as PNG, level RDOC_MIP (0).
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
    T = {t.resourceId: t for t in ctrl.GetTextures()}
    names = {x.resourceId: x.name for x in ctrl.GetResources()}
    C = rd.GPUCounter.SamplesPassed
    seen = {c.eventId: c.value.u64 for c in ctrl.FetchCounters([C])}
    cubes = collections.OrderedDict()
    for a in acts:
        ctrl.SetFrameEvent(a.eventId, False)
        st = ctrl.GetPipelineState()
        try: used = st.GetReadOnlyResources(rd.ShaderStage.Fragment, True)
        except TypeError: used = st.GetReadOnlyResources(rd.ShaderStage.Fragment)
        ps = st.GetShader(rd.ShaderStage.Fragment)
        o = T.get(a.outputs[0]) if len(a.outputs) else None
        for u in used:
            d = getattr(u, "descriptor", None)
            for b in ([d] if d is not None else getattr(u, "resources", [])):
                t = T.get(b.resource)
                if t is None or not t.cubemap: continue
                cubes.setdefault(b.resource, []).append((a.eventId, a.numIndices, a.numInstances, int(ps), "%dx%d" % (o.width, o.height) if o else "-", seen.get(a.eventId, -1)))
    for c, l in cubes.items():
        t = T[c]
        out.write("cube %d '%s' %dx%d mips %d %s: %d draws, %d shaders\n" % (int(c), names.get(c, ""), t.width, t.height, t.mips, t.format.Name(), len(l), len({x[3] for x in l})))
        out.write("   written: " + " ".join("%d:%s" % (u.eventId, str(u.usage).split(".")[-1]) for u in ctrl.GetUsage(c) if "Resource" not in str(u.usage))[:900] + "\n")
        for x in l: out.write("   eid %d n %d x%d ps %d rt %s samples %d\n" % x)
        if os.environ.get("RDOC_SAVE"):
            for f in range(6):
                s = rd.TextureSave(); s.resourceId = c; s.destType = rd.FileType.PNG; s.slice.sliceIndex = f; s.mip = int(os.environ.get("RDOC_MIP", "0"))
                s.alpha = rd.AlphaMapping.Discard
                ctrl.SaveTexture(s, os.path.join(os.environ["RDOC_SAVE"], "cube%d_%d.png" % (int(c), f)))
    ctrl.Shutdown(); cf.Shutdown()
except Exception:
    out.write(traceback.format_exc())
finally:
    out.close(); rd.ShutdownReplay(); os._exit(0)
