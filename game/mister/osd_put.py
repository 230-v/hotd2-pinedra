"""osd_put.py osd.txt REST: as Pinedra Collection's "pinedra_osd.py put", but in this order: its Video page (REST's first lines), the game's
lines, their pages, then "Pause" and "Reset". --text: print it alone"""
import sys
sys.path.insert(0, '/media/fat/pinedra')
import pinedra_osd as o
text = '--text' in sys.argv
without = [x[10:] for x in sys.argv if x.startswith('--without=')]      # (a line this version has no use for; the others keep their bits)
a = [x for x in sys.argv[1:] if x[:2] != '--']
rest = [i for i in open(a[1]).read().replace('\n', '').split(';') if i]
draw = [i for i in rest if i[0] == 'P']                 # the Video page
last = [i for i in rest if i[0] != 'P' and i != '-']      # what MiSTer does not draw: at the end
E = [e for e in o.parse(a[0]) if e[0] in ('page', 'sep') or e[1] not in without]
first = {}                                              # (a page named twice is one page: a line added later stands at the file's end, for the bits, and in its page all the same)
for e in E:
    if e[0] == 'page': first.setdefault(e[2], e[1])
same = {e[1]: first[e[2]] for e in E if e[0] == 'page'}
E = [e if e[0] == 'page' else e[:-1] + (same.get(e[-1], e[-1]),) for e in E if e[0] != 'page' or same[e[1]] == e[1]]
# the user, 2026-12-31: the save states stand on the main page, as in most cores, and a page with a single line needs no page; "Cheats" stays one, whatever is in it. The lines' bits stay, so
# saved choices do too. Order: the pages, the save states, the single lines, then Pause and Reset
# (the user's order for all games: Video at the top; the game's own Video lines join the core's page of that name; the frame counter a line of the main page, 2027-01-01)
pv = [e[1] for e in E if e[0] == 'page' and e[2] == 'Video']
video = [e for e in E if e[0] not in ('page', 'sep') and e[-1] in pv]
E = [e for e in E if e not in video and not (e[0] == 'page' and e[1] in pv) and not (e[0] == 'sep' and e[-1] in pv)]
E = [e for e in E if not (e[0] in ('page', 'sep') and not any(x[0] not in ('page', 'sep') and x[-1] == e[1 if e[0] == 'page' else -1] for x in E) and e[-1 if e[0] == 'sep' else 1])]      # (a page left empty)
video = [e[:-1] + (1,) for e in video]
up = []
for p in [e for e in E if e[0] == 'page' and e[2] not in ('Cheats', 'Video')]:
    own = [e for e in E if e[0] not in ('page', 'sep') and e[-1] == p[1]]
    if p[2] in ('Savestates', 'System') or len(own) == 1:
        E = [e for e in E if e != p and not (e[0] != 'page' and e[-1] == p[1])]
        up += [('sep', 0)] * (p[2] == 'Savestates' or not up or up[-1][1] == 'loadstate') + [e[:-1] + (0,) for e in own]
E += up
reset = [e for e in E if e[1] in ('pause', 'reset')]         # the main page: the pages, then these
main = [e for e in E if e not in reset]
tail = ''.join(i + ';' for i in last)
t = ''.join(i + ';' for i in draw[:1]) + o.compose(video) + ''.join(i + ';' for i in draw[1:]) + '-;' + o.compose(main) + ('-;' + o.compose(reset) if reset else '') + tail
if o.order_fault(t) or len(t) > o.ROOM: sys.exit('osd_put: %s' % (o.order_fault(t) or len(t)))
if text: print(t); print(len(t), file=sys.stderr); sys.exit(0)
c = o.Core()
if not c.able(): sys.exit('osd_put: this core shows no lines of a game')
c.put(t)
for n, v in o.values(E + video, c.r64(0x2010)): print('PND_OSD_%s=%d' % (n.upper(), v))
print('PND_OSD_MAP=%s' % o.table(E + video)); print('PND_OSD_PULSED=0x%016x' % c.r64(0x2018))
