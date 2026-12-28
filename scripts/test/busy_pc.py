"""busy_pc.py N SECONDS: N ordinary programs that each keep a CPU busy (normal priority, at most 90 s), to test the game on a busy PC."""
import sys,time,multiprocessing as m
def f(s):
    t=time.time()+s
    while time.time()<t:
        for _ in range(100000): pass
if __name__=='__main__':
    n,s=int(sys.argv[1]),min(90,float(sys.argv[2])); p=[m.Process(target=f,args=(s,)) for _ in range(n)]
    [x.start() for x in p]; [x.join() for x in p]
