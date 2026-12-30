"""osd_put.py osd.txt REST: as Pinedra Collection's "pinedra_osd.py put", but in this order: its Video page (REST's first lines), the game's
lines, their pages, then "Pause" and "Reset". --text: print it alone"""
import sys
sys.path.insert(0, '/media/fat/pinedra')
import pinedra_osd as o
text = '--text' in sys.argv
a = [x for x in sys.argv[1:] if x != '--text']
rest = [i for i in open(a[1]).read().replace('\n', '').split(';') if i]
draw = [i for i in rest if i[0] == 'P']                 # the Video page
last = [i for i in rest if i[0] != 'P' and i != '-']      # what MiSTer does not draw: at the end
E = o.parse(a[0])
reset = [e for e in E if e[1] in ('pause', 'reset')]         # the main page: the pages, then these two
main = [e for e in E if e not in reset]
tail = ''.join(i + ';' for i in last)
t = ''.join(i + ';' for i in draw) + '-;' + o.compose(main) + ('-;' + o.compose(reset) if reset else '') + tail
if o.order_fault(t) or len(t) > o.ROOM: sys.exit('osd_put: %s' % (o.order_fault(t) or len(t)))
if text: print(t); print(len(t), file=sys.stderr); sys.exit(0)
c = o.Core()
if not c.able(): sys.exit('osd_put: this core shows no lines of a game')
c.put(t)
for n, v in o.values(E, c.r64(0x2010)): print('PND_OSD_%s=%d' % (n.upper(), v))
print('PND_OSD_MAP=%s' % o.table(E)); print('PND_OSD_PULSED=0x%016x' % c.r64(0x2018))
