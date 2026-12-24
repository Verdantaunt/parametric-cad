"""The drawing kit for the app's icons: shapes on a 32 x 32 grid.

One light (from above), pale grey bodies, light blue where the tool does something, no black edges:
parts are kept apart by a cut-out gap instead. Needs `pip install shapely`.
"""
import math
from shapely.geometry import Polygon, LineString, Point, box as _box, MultiPolygon
from shapely.ops import unary_union
from shapely import affinity
# colours are tokens; a style gives them values
# (@ink = the colour the app asks for: normally the text colour)
STY = {
 'dark':  {'gF':'d7d9dc','gT':'f4f5f6','gS':'aeb3ba','bF':'8ecbf7','bT':'c3e5fd','bS':'5fa8dd','oF':'f2ab63','oT':'fbd0a0','oS':'d18a45','vF':'b98af2','vT':'dcc4fb','vS':'9565d4',
           'ln':'@ink','ac':'7ec8fb','gr':'63df8b','or':'f2ab63','ye':'f5cf72','rd':'e9707b','cr':'fa5563','cp':'ff9aa3','dk':'59636f','hl':'39424d','wh':'ffffff'},
 'light': {'gF':'b4bac1','gT':'d3d7db','gS':'858d97','bF':'55a9e6','bT':'93cdf5','bS':'2f7fbd','oF':'e58f36','oT':'f4b878','oS':'b96c1d','vF':'9d66e0','vT':'c3a0f0','vS':'7443b8',
           'ln':'@ink','ac':'2b8bd6','gr':'2aa957','or':'e07f1c','ye':'eeb93a','rd':'d8434f','cr':'d42a39','cp':'e8808a','dk':'4d5762','hl':'4a545f','wh':'ffffff'}}
def mix(a,b,t): return ''.join('%02x'%round(int(a[i:i+2],16)*(1-t)+int(b[i:i+2],16)*t) for i in(0,2,4))
def rect(x,y,w,h): return _box(x,y,x+w,y+h)
def circ(x,y,r,n=48): return Polygon([(x+r*math.cos(2*math.pi*i/n),y+r*math.sin(2*math.pi*i/n)) for i in range(n)])
def ell(x,y,a,b): return affinity.scale(circ(x,y,1),a,b)
def arc(x,y,r,a0,a1,n=20,ry=None):
    ry=ry or r; return [(x+r*math.cos(math.radians(a0+(a1-a0)*i/n)),y+ry*math.sin(math.radians(a0+(a1-a0)*i/n))) for i in range(n+1)]
def poly(*p): return Polygon(p)
def sh(g,dx,dy): return affinity.translate(g,dx,dy)
class Ico:
    def __init__(s,style): s.st=style; s.P=STY[style]; s.items=[]  # (geom,color)
    def c(s,k): return s.P.get(k,k)
    def add(s,g,k,gap=0):
        if gap: s.cut(g.buffer(gap,join_style=2,mitre_limit=2))
        s.items.append((g,s.c(k)))
    def cut(s,g): s.items=[(a.difference(g),c) for a,c in s.items]; s.items=[(a,c) for a,c in s.items if a.area>.02]
    def line(s,pts,k='ln',w=1.5,gap=0,cap=2,closed=False):
        g=(Polygon(pts).exterior if closed else LineString(pts)).buffer(w/2,cap_style=cap,join_style=2,mitre_limit=3)
        s.add(g,k,gap); return g
    def arrow(s,p0,p1,k='ln',w=1.5,h=4.2,gap=0,both=False,hw=.55):
        dx,dy=p1[0]-p0[0],p1[1]-p0[1]; l=math.hypot(dx,dy); dx/=l;dy/=l
        def head(x,y,dx,dy): return poly((x,y),(x-dx*h-dy*h*hw,y-dy*h+dx*h*hw),(x-dx*h+dy*h*hw,y-dy*h-dx*h*hw))
        a=(p0[0]+dx*h*.8,p0[1]+dy*h*.8) if both else p0
        g=[LineString([a,(p1[0]-dx*h*.8,p1[1]-dy*h*.8)]).buffer(w/2,cap_style=2),head(*p1,dx,dy)]
        if both: g.append(head(*p0,-dx,-dy))
        s.add(unary_union(g),k,gap)
    def curve(s,pts,k='ln',w=1.5,h=4.2,gap=0):      # arrow along a curve
        (x0,y0),(x1,y1)=pts[-3],pts[-1]; l=math.hypot(x1-x0,y1-y0); dx,dy=(x1-x0)/l,(y1-y0)/l
        tip=(x1+dx*h*.75,y1+dy*h*.75); hd=poly(tip,(tip[0]-dx*h-dy*h*.55,tip[1]-dy*h+dx*h*.55),(tip[0]-dx*h+dy*h*.55,tip[1]-dy*h-dx*h*.55))
        s.add(unary_union([LineString(pts).buffer(w/2,cap_style=2),hd]),k,gap)
    def node(s,x,y,k='ac',q=1.6,gap=.0): s.add(rect(x-q,y-q,2*q,2*q),k,gap)
    def dot(s,x,y,r,k,gap=0): s.add(circ(x,y,r),k,gap)
    def plus(s,x,y,q=5,w=3.2,k='gr',gap=1.1): s.add(unary_union([rect(x-q,y-w/2,2*q,w),rect(x-w/2,y-q,w,2*q)]),k,gap)
    def tone(s,k,nx,ny):          # face colour from which way it points
        T,F,S=s.c(k+'T'),s.c(k+'F'),s.c(k+'S'); t=math.atan2(max(nx,0),max(-ny,0))/(math.pi/2)
        return mix(T,S,t)
    def solid(s,front,d=5,k='g',gap=1.0,dy=None,wall=None,through=True,top=None):
        """A front outline pushed back up and to the right."""
        D=(d,-(dy if dy is not None else d)); front=Polygon(front.exterior,front.interiors); ext=list(Polygon(front.exterior).exterior.coords)[:-1]
        ar=sum(ext[i][0]*ext[(i+1)%len(ext)][1]-ext[(i+1)%len(ext)][0]*ext[i][1] for i in range(len(ext)))
        if ar<0: ext=ext[::-1]
        quads=[];n=len(ext)
        for i in range(n):
            a,b=ext[i],ext[(i+1)%n]; ex,ey=b[0]-a[0],b[1]-a[1]; l=math.hypot(ex,ey)
            if l<1e-6: continue
            nx,ny=ey/l,-ex/l
            if nx*D[0]+ny*D[1]>1e-6: quads.append((Polygon([a,b,(b[0]+D[0],b[1]+D[1]),(a[0]+D[0],a[1]+D[1])]).buffer(0),nx,ny,a,b))
        sil=unary_union([Polygon(front.exterior),sh(Polygon(front.exterior),*D)]+[q[0] for q in quads]).buffer(.01)
        if gap: s.cut(sil.buffer(gap,join_style=2,mitre_limit=2))
        quads.sort(key=lambda q:-( (q[3][0]+q[4][0])-(q[3][1]+q[4][1]) )*-1)
        done=unary_union([q[0] for q in quads]) if quads else None
        # paint nearest last; each strip covers the ones after it too, so no seams show
        col={}
        for q in quads: s.items.append((q[0].buffer(.12,join_style=2).intersection(sil),s.tone(k,q[1],q[2])))
        s.items.append((front,s.c(k+'F')))
        for h in front.interiors:
            H=Polygon(h); back=sh(H,*D); wl=H.difference(back) if through else H
            s.items.append((wl,s.c(wall or k+'S')))
        return sil
    def svg(s,size,extra='',ink='eef0f2'):
        o=[]
        def rings(p): return ''.join('M'+'L'.join('%.2f %.2f'%c for c in list(r.coords)[:-1])+'Z' for r in [p.exterior,*p.interiors])
        for g,c in s.items:
            gs=[p for p in (g.geoms if hasattr(g,'geoms') else [g]) if p.geom_type=='Polygon' and p.area>.01]
            if gs: o.append(f'<path fill="#{(ink if c[0]=='@' else c)}" fill-rule="evenodd" d="{"".join(map(rings,gs))}"/>')
        return f'<svg width="{size}" height="{size}" viewBox="0 0 32 32" {extra}>{"".join(o)}</svg>'
