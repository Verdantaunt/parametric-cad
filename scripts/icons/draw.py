"""Every icon in the app, one function each; the names are those of ui::Icon in src/Ui.h."""
from kit import *
def cyl(i,x,y,w,h,k,ry=None,gap=1,hole=0):
    a=w/2;b=ry or w*.19;cx=x+a
    body=unary_union([rect(x,y,w,h),ell(cx,y+h,a,b),ell(cx,y,a,b)])
    if gap:i.cut(body.buffer(gap))
    n=14
    for j in range(n):     # round shading in upright strips, each one covering the rest
        t=j/n; X=x+w*t; f=(t-.3); c=mix(i.c(k+'F'),i.c(k+'T'),max(0,.55-abs(f)*3)) if t<.48 else mix(i.c(k+'F'),i.c(k+'S'),min(1,(t-.42)*1.9))
        i.items.append((body.intersection(rect(X,y-b-1,w-w*t+1,h+2*b+2)),c))
    i.items.append((ell(cx,y,a,b),i.c(k+'T')))
    if hole:i.items.append((ell(cx,y,a*hole,b*hole),i.c('hl')))
I={}
def ico(f): I[f.__name__]=f; return f
@ico
def Sketch(i):
    i.line([(4,4),(26,4),(26,17)],w=1.3); i.line([(4,4),(4,26),(17,26)],w=1.3)
    i.line([(9.5,9.5)]+arc(9.5,9.5,11,0,90),'ac',1.6,closed=True)
    for p in((4,4),(26,4),(4,26)): i.node(*p,'ln',1.9,1)
    i.plus(24.5,24.5)
@ico
def Extrude(i):
    i.solid(rect(3,25.6,17,3.4),5.5,'g',0); i.solid(rect(3,9,17,15.4),5.5,'b',0); i.arrow((29,27),(29,4),w=1.4)
@ico
def Revolve(i):
    o=arc(14.5,33,19,-130,-50); q=arc(14.5,33,11.5,-50,-130)
    f=Polygon(o+q); i.solid(f,3.6,'b',0,dy=3.6)
    a,b=o[-1],q[0]; D=(3.6,-3.6); i.add(Polygon([a,b,(b[0]+D[0],b[1]+D[1]),(a[0]+D[0],a[1]+D[1])]),'gT')
    i.curve(arc(16,30,24.6,-62,-117),w=1.4)
@ico
def Loft(i):
    i.solid(poly((3,25.5),(22,25.5),(22,29),(3,29)),6.5,'g',0,dy=5)
    A=[(6,24.6),(20.4,24.6),(18.6,8),(10.2,8)]; B=[(20.4,24.6),(25,21),(21.6,6.5),(18.6,8)]
    sil=unary_union([Polygon(A),Polygon(B),ell(15.9,7.2,5.8,2.6)]); i.cut(sil.buffer(1))
    i.items+=[(Polygon(A),i.c('bF')),(Polygon(B).union(ell(15.9,7.2,5.8,2.6)),i.c('bS')),(ell(15.9,7.2,5.8,2.6),i.c('bT'))]
@ico
def Sweep(i):
    n=16; cx,cy=27,29
    O=lambda r,a,b:Polygon(arc(cx,cy,r[1],a,b)+arc(cx,cy,r[0],b,a))
    full=O((8.5,20),180,268)
    for j in range(n):
        t=j/n; r1=20-11.5*t; c=mix(i.c('bF'),i.c('bT'),max(0,1-abs(t-.25)*4)) if t<.5 else mix(i.c('bF'),i.c('bS'),(t-.45)*1.8)
        i.items.append((O((8.5,r1),180,268),c))
    i.add(ell(26.4,14.8,2.9,5.8),'gT',.9)
@ico
def Hole(i):
    f=rect(3,9,20,20).difference(circ(13,19,6.3)); D=5.5
    i.solid(f,D,'g',0,wall='bF')
    H=circ(13,19,6.3); i.add(H,'bF'); i.add(H.intersection(circ(16.2,15.8,6.3)),'hl')
@ico
def Thread(i):
    cyl(i,9.5,9,13,20,'b',2.4,0)
    core=rect(9.5,12,13,17)
    for y in (13.5,18,22.5,27): i.add(poly((8,y+1.2),(24,y-2.4),(24,y-.5),(8,y+3.1)),'bT'); i.add(poly((9.5,y+3),(22.5,y-.1),(22.5,y+.9),(9.5,y+4)),'bS')
    i.solid(poly((5.5,5.5),(22,5.5),(22,10.5),(5.5,10.5)),3.6,'g',1)
@ico
def Pattern(i):
    i.line([(6,6),(26,6)],w=1.3);i.line([(6,6),(6,26),(26,26)],w=1.3)
    for k,(x,y) in zip('gbbb',((6,6),(26,6),(6,26),(26,26))): i.add(rect(x-3.6,y-3.6,7.2,7.2),k+'F',1.2)
@ico
def Mirror(i):
    i.add(poly((2.5,27),(13,27),(13,6)),'gF'); i.add(poly((29.5,27),(19,27),(19,6)),'bF')
    for y in range(3,30,5): i.add(rect(15.35,y,1.3,3),'ln')
@ico
def Mesh(i):
    k='v'; O=(15,16); R=[(15,3),(27,9.5),(26.5,22.5),(15,29.5),(3.5,22.5),(3,9.5)]; A,B,C=(15,10.5),(20.8,20),(9.2,20)
    F=[((R[0],R[1],A),.55),((R[1],B,A),.2),((R[1],R[2],B),-.55),((R[2],R[3],B),-.95),((R[3],C,B),-.35),((R[3],R[4],C),-.2),((R[4],R[5],C),.25),((R[5],A,C),.5),((R[5],R[0],A),1),((A,B,C),0)]
    for t,b in F: i.items.append((Polygon(t).buffer(-.22,join_style=2),mix(i.c('vF'),i.c('vT' if b>0 else 'vS'),abs(b)))) 
@ico
def Fillet(i):
    a=arc(9,21,13,-90,0,16); f=Polygon([(3,29),(3,8)]+a+[(22,29)]); i.solid(f,6,'g',0)
    D=(6,-6)
    band=Polygon(a+[(x+D[0],y+D[1]) for x,y in a[::-1]]); i.cut(band.buffer(.7,join_style=2).difference(Polygon(f.exterior)))
    for j in range(len(a)-1):
        q=Polygon(a[j:]+[(x+D[0],y+D[1]) for x,y in a[j:][::-1]]); i.items.append((q,mix(i.c('bT'),i.c('bS'),j/(len(a)-2))))
@ico
def Chamfer(i):
    a=[(11.5,8),(22,18.5)]; f=Polygon([(3,29),(3,8)]+a+[(22,29)]); i.solid(f,6,'g',0)
    band=Polygon(a+[(x+6,y-6) for x,y in a[::-1]]); i.cut(band.buffer(.7,join_style=2).difference(Polygon(f.exterior))); i.items.append((band,i.c('bF')))
@ico
def Shell(i):
    i.solid(rect(3,8.5,20.5,20.5),5.5,'g',0); x0,y0,x1,y1=6.6,12.1,19.9,25.4; q=5
    i.add(rect(x0,y0,x1-x0,y1-y0),'bT'); i.add(poly((x0,y0),(x0+q,y0),(x0+q,y1-q),(x0,y1)),'bS'); i.add(poly((x0,y1),(x0+q,y1-q),(x1,y1-q),(x1,y1)),'bF')
@ico
def PressPull(i):
    i.solid(rect(2,8.5,5,20.5),5.5,'g',0); i.solid(rect(10,8.5,5.5,20.5),5.5,'b',1); i.arrow((19.5,18.8),(31,18.8),w=1.5,gap=1)
@ico
def Move(i):
    for d in((0,-1),(0,1),(1,0),(-1,0)): i.arrow((16,16),(16+13.5*d[0],16+13.5*d[1]),w=1.7,h=5,hw=.62)
@ico
def Combine(i):
    i.solid(poly((2.5,15),(11,15),(11,8.5),(24,8.5),(24,20.5),(16.5,20.5),(16.5,29),(2.5,29)),5.5,'b',0)
@ico
def Split(i):
    i.solid(rect(3,20.8,19,8.2),6,'g',0); i.solid(rect(3,8.8,19,7),6,'b',1)
    i.line([(1,18.3),(22.8,18.3),(30.5,10.8)],'or',1.4,.7)
@ico
def Params(i):
    i.add(rect(3,4.5,26,23),'gT'); i.add(rect(3,4.5,26,5.6),'bF')
    for y in(15.4,21.2): i.add(rect(3,y,26,1.1),'gS')
    i.add(rect(13,10.1,1.1,17.4),'gS')
    for y,w in((12.1,9),(18,6),(23.7,8)): i.add(rect(16.5,y,w,1.4),'bS')
@ico
def Joint(i):
    i.solid(rect(2.5,21.5,20,7.5),6,'g',0); cyl(i,10,7.5,11,12,'b',2.6,1)
    i.curve(arc(15.5,8,12,205,325,ry=6.5),'or',1.4,4)
@ico
def Measure(i):
    i.line([(3.2,4),(3.2,14)],w=1.3);i.line([(28.8,4),(28.8,14)],w=1.3);i.arrow((4.4,9),(27.6,9),w=1.3,h=3.8,both=True)
    i.add(rect(2.5,18,27,8.5),'ye')
    for j in range(8): i.add(rect(5+j*3.05,18,1,4.6 if j%2==0 else 2.8),'dk')
@ico
def Section(i):
    i.solid(rect(3,9,9.5,20),6,'g',0)
    f=Polygon([(12.5,9),(18.5,3),(18.5,23),(12.5,29)]); i.add(f,'bF')
    i.add(poly((14.1,14),(16.9,11.2),(16.9,18.6),(14.1,21.4)),'hl')
    i.line([(22.5,2.5),(22.5,24)],'or',1.4); i.arrow((22.5,13),(30,13),'or',1.4,4)
@ico
def Export(i):
    i.add(poly((3,17),(7,17),(7,25),(25,25),(25,17),(29,17),(29,29),(3,29)),'gF'); i.arrow((16,21.5),(16,3),'ac',4,9,hw=.72)
@ico
def Import(i):
    i.add(poly((3,17),(7,17),(7,25),(25,25),(25,17),(29,17),(29,29),(3,29)),'bF'); i.arrow((16,2.5),(16,21.8),'gr',4,9,hw=.72)
@ico
def Component(i):
    i.solid(rect(2.5,19,10.5,10.5),3.6,'g',0); i.solid(rect(16,19,9.5,10.5),3.6,'g',1); i.solid(rect(8.5,6.2,9.5,8.6),3.6,'b',1)
@ico
def Line(i): i.line([(5,27),(27,5)],w=1.5); i.node(5,27,q=2);i.node(27,5,q=2)
@ico
def Rect(i): i.line([(4,8),(28,8),(28,24),(4,24)],w=1.5,closed=True); i.node(4,24,q=2);i.node(28,8,q=2)
@ico
def Circle(i): i.line(arc(16,16,12,0,360,60)[:-1],w=1.5,closed=True); i.arrow((9,23),(23,9),'ac',1.4,4.2,both=True)
@ico
def Arc(i):
    a=arc(16,25,13,-172,-8,40); i.line(a,w=1.5)
    for p in(a[0],a[20],a[-1]): i.node(*p,q=2)
@ico
def Trim(i):
    i.line([(3,20),(29,20)],w=1.5); i.line([(16,29),(16,20)],w=1.5)
    for y in(15.2,10.4,5.6): i.line([(16,y+2.6),(16,y-.2)],'rd',1.6)
@ico
def Dimension(i): i.line([(4,5),(4,28)],w=1.5);i.line([(28,5),(28,28)],w=1.5);i.arrow((5.2,12),(26.8,12),'ac',1.4,4.4,both=True)
@ico
def Tangent(i): i.line([(9.6,2.2),(30,18.2)],'cp',1.7); i.line(arc(12,19,9,0,360,50)[:-1],'cr',1.9,closed=True)
@ico
def Parallel(i): i.line([(4,23),(20,5)],'cr',1.9); i.line([(12,27),(28,9)],'cr',1.9)
@ico
def Equal(i): i.add(rect(5,9,22,4.4),'cr'); i.add(rect(5,18.5,22,4.4),'cr')
def put(i,name,x,y,z):                 # another icon, smaller, at x, y
    o=Ico(i.st); I[name](o); i.items+=[(affinity.translate(affinity.scale(g,z,z,origin=(0,0)),x,y),c) for g,c in o.items]
def page(i,x=6,y=2.5,w=20,h=27,f=6.5,k='gT'):      # a sheet of paper with a folded corner
    i.add(poly((x,y),(x+w-f,y),(x+w-f,y+f),(x+w,y+f),(x+w,y+h),(x,y+h)),k,1); i.add(poly((x+w-f+.9,y),(x+w,y+f-.9),(x+w-f+.9,y+f-.9)),'gS')
def bars(i,x,ys,ws,k='gS',h=1.6):
    for y,w in zip(ys,ws): i.add(rect(x,y,w,h),k)
def ring(x,y,a,b): return circ(x,y,a).difference(circ(x,y,b))
def ball(i,x,y,r,k,gap=0):
    if gap: i.cut(circ(x,y,r+gap))
    n=9
    for j in range(n):
        t=j/(n-1); q=circ(x-r*.34*t,y-r*.38*t,r*(1-.8*t)); i.items.append((q,mix(i.c(k+'S'),i.c(k+'F'),t*1.7) if t<.58 else mix(i.c(k+'F'),i.c(k+'T'),(t-.5)*2)))

# ---- top bar -------------------------------------------------------------------------------------
@ico
def Data(i):
    for a in range(3):
        for b in range(3): i.add(rect(4+a*8.5,4+b*8.5,7,7),'ln')
@ico
def New(i): i.add(poly((6,3),(17.5,3),(17.5,11.5),(26,11.5),(26,29),(6,29)),'ln'); i.add(poly((19.2,3),(26,9.8),(19.2,9.8)),'ln')
@ico
def Open(i):
    i.add(poly((3,6),(12,6),(14.5,9.5),(26,9.5),(26,12.6),(8.6,12.6),(3,24)),'ln'); i.add(poly((9.8,14.2),(31,14.2),(25.6,27),(4,27)),'ln')
@ico
def Save(i):
    g=poly((4,4),(23.5,4),(28,8.5),(28,28),(4,28)).difference(rect(9.5,4,12,7.8)).difference(rect(8.5,17,15,11)); i.add(g,'ln')
    i.add(rect(16.4,4,3.2,5.8),'ln'); bars(i,10.5,(19.5,23.5),(11,11),'ln',1.7)
def turn(i,m):
    a=arc(17,20,10.5,-150,-15,24); f=lambda p:(p[0],p[1]) if m else (32-p[0],p[1])
    body=LineString(arc(17.5,21.5,11,-140,-10,24)).buffer(1.35,cap_style=2); hd=poly((2.8,18.2),(5.2,6.6),(14.4,14.6)); g=unary_union([body,hd])
    i.add(g if m else affinity.scale(g,-1,1,origin=(16,0)),'ln')
@ico
def Undo(i): turn(i,1)
@ico
def Redo(i): turn(i,0)
@ico
def Search(i): i.add(ring(13,13,9.2,7),'ln'); i.line([(19.8,19.8),(28.5,28.5)],w=2.8)
@ico
def Settings(i):
    g=[circ(16,16,9.6)]+[affinity.rotate(poly((13.3,2.8),(18.7,2.8),(19.8,9),(12.2,9)),k*45,origin=(16,16)) for k in range(8)]
    i.add(unary_union(g).difference(circ(16,16,4.6)),'ln')
@ico
def History(i):
    i.curve(arc(17,16,11.5,130,-172,48),w=2,h=5.5); i.line([(17,9),(17,16.5),(22.5,19.5)],w=2)
@ico
def Theme(i): i.add(ring(16,16,12.5,10.6),'ln'); i.add(circ(16,16,9).intersection(rect(16,0,16,32)),'ln')

# ---- solids --------------------------------------------------------------------------------------
@ico
def Body(i): i.solid(rect(3.5,9.5,19,19),6,'g',0)
@ico
def Box(i): i.solid(rect(3.5,9.5,19,19),6,'b',0)
@ico
def Cylinder(i): cyl(i,5,7.5,22,17.5,'b',4.6,0)
@ico
def Tube(i): cyl(i,5,7.5,22,17.5,'b',4.6,0,.62)
@ico
def Sphere(i): ball(i,16,16,13,'b')
@ico
def Torus(i):
    o=ell(16,17,14,9.6); n=10
    for j in range(n): t=j/(n-1); i.items.append((ell(16,17-2.6*t,14-3.6*t,9.6-3.9*t),mix(i.c('bS'),i.c('bT'),t)))
    i.items.append((ell(16,14.7,8.6,3.6),i.c('bF'))); i.cut(ell(16,15.8,6.6,2.7)); i.items.append((poly(*arc(16,15.8,6.6,180,360,24,ry=2.7),*arc(16,16.9,6.6,360,180,24,ry=1.6)).buffer(0).intersection(ell(16,15.8,6.6,2.7)),i.c('bS')))
@ico
def Nut(i):
    h=lambda y,q=1:poly(*[(16+13.4*q*math.cos(math.radians(60*k)),y+7.6*q*math.sin(math.radians(60*k))) for k in range(6)])
    b=list(h(12).exterior.coords)[:-1]; H=9
    for (a,c),t in zip(((b[2],b[3]),(b[1],b[2]),(b[0],b[1])),('gF','gF','gS')): i.items.append((poly(a,c,(c[0],c[1]+H),(a[0],a[1]+H)),mix(i.c('gF'),i.c('gS'),{'gS':1,'gF':0}[t] if a!=b[2] else .0)))
    i.items.append((poly(b[2],b[3],(b[3][0],b[3][1]+H),(b[2][0],b[2][1]+H)),mix(i.c('gF'),i.c('gT'),.5)))
    i.items.append((h(12),i.c('gT'))); e=ell(16,12,7.2,4.1); i.items.append((e,i.c('bF'))); i.items.append((e.intersection(ell(16,14.4,7.2,4.1)),i.c('hl')))
@ico
def Rib(i):
    i.solid(rect(2.5,25.2,22,4),5,'g',0); i.solid(rect(2.5,7,4,17.2),5,'g',0)
    i.solid(poly((8.3,11),(22.5,24.2),(8.3,24.2)),2.4,'b',.9)
@ico
def Coil(i):
    n=5
    for k in range(n): y=5.6+k*5.1; i.add(LineString(arc(16,y+1.4,9.6,0,-180,24,ry=2.6)).buffer(1.25),'bS')
    for k in range(n):
        y=5.6+k*5.1; f=[(x,yy-(x-16)*.13+1.2) for x,yy in arc(16,y,9.6,180,0,24,ry=3)]; i.add(LineString(f).buffer(1.7),'bT' if k==0 else 'bF',.7)
@ico
def Pipe(i):
    b=unary_union([rect(3,10,20,13),ell(3.6,16.5,2,6.5)])
    for j in range(12):
        t=j/12; c=mix(i.c('bF'),i.c('bT'),max(0,1-abs(t-.22)*4)) if t<.45 else mix(i.c('bF'),i.c('bS'),(t-.4)*1.7); i.items.append((b.intersection(rect(0,10+13*t,32,14)),c))
    i.add(ell(24.4,16.5,3.9,6.5),'gT',.8); i.add(ell(24.4,16.5,2.4,4.3),'hl')
@ico
def Cut(i):
    i.solid(poly((3,9),(13,9),(13,19),(23,19),(23,29),(3,29)),5.5,'g',0)
    i.solid(rect(15.6,7.4,8.6,8.6),4.6,'b',1); 
@ico
def Hook(i):
    i.solid(poly((4,3.6),(8.6,3.6),(13.6,10.2),(9,10.2),(9,29),(4,29)),3,'b',0); i.solid(poly((15,14.5),(25,14.5),(25,29),(15,29)),4.4,'g',1)
@ico
def LidBox(i):
    i.solid(rect(3,18.5,20,10.5),6,'g',0)
    i.solid(rect(3,9,20,4),6,'b',1)
@ico
def PrintedHinge(i):
    i.solid(poly((2,22.5),(12,22.5),(12,26),(2,26)),7,'g',0,dy=9); i.solid(poly((13.5,22.5),(23.5,22.5),(23.5,26),(13.5,26)),7,'b',0,dy=9)
    for k in range(3):
        x,y=11.2+k*2.7,20.8-k*3.7; i.solid(circ(x+1.6,y+2,2.5),2.2,'b' if k==1 else 'g',.6,dy=2.8)
    i.line([(2,29.2),(24,29.2)],'or',1.5)
@ico
def Scale(i):
    i.line([(5,4),(28,4),(28,27)],'gS',1.3); i.add(rect(4,3.4,1.3,8.4),'gS'); i.add(rect(20.4,26.4,8.3,1.3),'gS')
    i.solid(rect(3.5,18.6,10.5,10.5),3.6,'b',1); i.arrow((19,13.4),(26,6.4),'or',1.6,4.6)
@ico
def LayFlat(i):
    i.solid(rect(2,26,22,3),5.5,'g',0,dy=4); i.solid(poly((4.5,24.4),(21,24.4),(9.5,11)),4.6,'b',.9,dy=3.4)
    i.curve(arc(14,16,12.4,-120,-22),'or',1.5,4.4)

# ---- construction --------------------------------------------------------------------------------
def sheet(i,x,y,k,w=17,d=9,h=8,gap=1): i.add(poly((x,y),(x+d,y-h),(x+d+w,y-h),(x+w,y)),k,gap)
@ico
def ConOffset(i): sheet(i,3,28.5,'bF'); sheet(i,3,13,'or'); i.arrow((16,25.5),(16,11.5),'wh' if i.st=='dark' else 'ln',1.5,4.4,.8)
@ico
def ConAngle(i):
    i.add(poly((3,28),(11,20),(29.5,20),(21.5,28)),'bF'); i.add(poly((3,28),(11,20),(24,3.5),(16,11.5)),'or',1); i.line(arc(8.5,24.5,17,-46,-14),'ln',1.4)
@ico
def ConTangent(i): cyl(i,3,11.5,15,14,'b',3.2,0); i.add(poly((19.4,12.5),(28.5,3.4),(28.5,20.4),(19.4,29.5)),'or',1)
@ico
def ConMid(i):
    for y,k in((29,'bF'),(20.8,'or'),(12.6,'bF')): sheet(i,3,y,k,h=7.2)
@ico
def ConThree(i):
    sheet(i,2.5,25,'or',w=17.5,d=9,h=18)
    for p in((7.2,22),(24.4,16.6),(13.6,9.8)): i.dot(*p,2.5,'bT' if i.st=='dark' else 'bS',1.1)
def axis(i,a,b,gap=.8): i.line([a,b],'or',1.8,gap)
@ico
def ConCylinder(i): cyl(i,7,11,18,12.5,'b',3.8,0); axis(i,(16,1.5),(16,11)); i.line([(16,28.6),(16,31)],'or',1.8)
@ico
def ConTwoPoints(i):
    axis(i,(2.5,28.5),(29.5,3.5))
    for p in((9.5,22),(22.5,10)): i.dot(*p,3,'bF',1)
@ico
def ConEdge(i): i.solid(rect(3.5,12.5,13,14.5),7,'b',0); axis(i,(16.5,1.5),(16.5,30.5))
@ico
def ConVertex(i): i.solid(rect(3.5,12,14.5,16),7.5,'b',0); i.dot(18,12,3.6,'or',1.1)
@ico
def ConCentre(i):
    i.add(ring(16,16,12.5,10.9),'bF'); i.dot(16,16,3,'or')
    for dx,dy in((1,0),(-1,0),(0,1),(0,-1)): i.line([(16+4.6*dx,16+4.6*dy),(16+8.6*dx,16+8.6*dy)],'or',1.4)

# ---- inspect -------------------------------------------------------------------------------------
@ico
def Mass(i):
    i.add(ring(16,7.4,4.6,2.6),'gS'); i.add(poly((8.6,10.6),(23.4,10.6),(28.8,29),(3.2,29)),'gF',.9)
    i.add(poly((8.6,10.6),(23.4,10.6),(24.1,13),(7.9,13)),'gT'); bars(i,10.5,(18,22.6),(11,7),'bS',2)
@ico
def Interference(i):
    i.solid(rect(3,8,12.5,12.5),4.5,'g',0); i.solid(rect(11,16.5,12.5,12.5),4.5,'b',1); i.add(poly((11,16.5),(15.5,12),(20,12),(20,16.4),(15.5,20.5),(11,20.5)),'rd')
@ico
def Overhang(i):
    i.solid(rect(9.5,16.5,9,12.5),4.5,'g',0); i.solid(rect(3,8.5,21,6),5,'g',0)
    i.add(rect(3,15.4,6,2),'or'); i.add(rect(19.4,15.4,4.6,2),'or',.6)
@ico
def ThinWall(i):
    i.solid(rect(3,9,20,20),5.5,'g',0); i.add(rect(5.6,11.6,12.4,14.8),'hl'); i.add(rect(20.6,9,2.4,20),'rd'); i.add(poly((20.6,9),(26.1,3.5),(28.5,3.5),(23,9)),'rd')
@ico
def Paint(i):
    d=unary_union([circ(13,14.4,7.6),poly((13,1.6),(6.1,11.2),(19.9,11.2))]); i.add(d,'bF'); i.add(d.difference(circ(9.6,11,12)),'bS')
    for x,k in((3,'rd'),(11,'or'),(19,'gr')): i.add(rect(x,24.4,6,5),k)
    i.add(rect(23.5,16.5,5.5,5),'vF')
@ico
def Contact(i):
    i.solid(rect(2,13,9.5,16),4,'g',0); i.solid(rect(16.5,13,9.5,16),4,'b',1); i.line([(14,14),(14,30)],'or',1.4,.5)
    for a in(-38,0,38): i.add(affinity.rotate(rect(14.7,1.8,1.6,4.6),a,origin=(15.5,12)),'or')

# ---- sketch --------------------------------------------------------------------------------------
def nodes(i,*p):
    for a in p: i.node(*a,q=2)
@ico
def Spline(i):
    p=[(4+24*t/40,16-9.5*math.sin(2*math.pi*t/40)) for t in range(41)]; i.line(p,w=1.5); nodes(i,p[0],p[20],p[-1])
@ico
def ArcCentre(i):
    a=arc(7,25,18.5,-90,0,30); i.line([a[0],(7,25),a[-1]],'or',1.2); i.line(a,w=1.5); nodes(i,(7,25),a[0],a[-1])
@ico
def CenterRect(i): i.line([(4,8),(28,8),(28,24),(4,24)],w=1.5,closed=True); nodes(i,(16,16),(28,8))
@ico
def Rect3(i): q=[(3.5,18.5),(17,5),(28.5,13.5),(15,27)]; i.line(q,w=1.5,closed=True); nodes(i,*q[:3])
@ico
def Circle2(i): i.line(arc(16,16,12,0,360,60)[:-1],w=1.5,closed=True); i.line([(6,16),(26,16)],'ac',1.3); nodes(i,(4,16),(28,16))
@ico
def Circle3(i): i.line(arc(16,16.5,11.5,0,360,60)[:-1],w=1.5,closed=True); nodes(i,*[arc(16,16.5,11.5,a,a+1,1)[0] for a in(-90,30,150)])
@ico
def Ellipse(i): i.line(arc(16,16,13,0,360,60,ry=8)[:-1],w=1.5,closed=True); nodes(i,(16,16),(29,16),(16,8))
@ico
def Slot(i): i.line(arc(10,16,7,90,270,20)+arc(22,16,7,-90,90,20),w=1.5,closed=True); nodes(i,(10,16),(22,16))
@ico
def SlotOverall(i): i.line(arc(10,16,7,90,270,20)+arc(22,16,7,-90,90,20),w=1.5,closed=True); i.line([(6,16),(26,16)],'ac',1.3); nodes(i,(3,16),(29,16))
@ico
def SlotCentre(i): i.line(arc(10,16,7,90,270,20)+arc(22,16,7,-90,90,20),w=1.5,closed=True); i.line([(16,16),(22,16)],'ac',1.3); nodes(i,(16,16),(23,16))
@ico
def SlotArc(i):
    i.line(list(LineString(arc(16,25,11.5,-150,-30,40)).buffer(4.8).exterior.coords)[:-1],w=1.5,closed=True); nodes(i,*[arc(16,25,11.5,a,a+1,1)[0] for a in(-150,-90,-30)])
@ico
def MidLine(i): i.line([(5,27),(27,5)],w=1.5); nodes(i,(16,16),(27,5)); i.arrow((18,22),(9.5,30.5),'ac',1.3,3.8)
@ico
def TanCircle(i): i.line([(3,28.5),(29,28.5)],w=1.5); i.line([(3,28.5),(16,3)],w=1.5); i.line(arc(17.4,19.6,8,0,360,50)[:-1],'ac',1.7,closed=True)
@ico
def SketchPoint(i): i.line([(16,6),(16,26)],w=1.5); i.line([(6,16),(26,16)],w=1.5); i.dot(16,16,3.4,'ac',1.1)
@ico
def Break(i): i.line([(3,24),(13.4,18.2)],w=1.6); i.line([(18.6,13.8),(29,8)],w=1.6); i.line([(12,10.5),(20,21.5)],'rd',1.6)
@ico
def Polygon_(i): i.line(arc(16,16,13,30,390,6)[:-1],w=1.5,closed=True); nodes(i,(16,16),(16,29))
I['Polygon']=I.pop('Polygon_')
@ico
def Gear(i):
    g=[circ(16,16,9.8,64)]+[affinity.rotate(poly((13.9,2.6),(18.1,2.6),(19.4,8),(12.6,8)),k*36,origin=(16,16)) for k in range(10)]
    i.line(list(unary_union(g).exterior.coords)[:-1],w=1.5,closed=True); i.line(arc(16,16,3.6,0,360,30)[:-1],'ac',1.5,closed=True)
@ico
def Text(i): i.add(poly((5,4.5),(27,4.5),(27,10.5),(25,10.5),(24,7),(17.9,7),(17.9,25.4),(21,26),(21,28),(11,28),(11,26),(14.1,25.4),(14.1,7),(8,7),(7,10.5),(5,10.5)),'ln')
@ico
def Project(i):
    sheet(i,3,30,'gF',h=7,w=17); i.solid(poly((3,10.6),(20,10.6),(20,13),(3,13)),9,'b',1,dy=7.5)
    for x in(8,20.5): i.arrow((x,14.6),(x,25.4),'or',1.4,4,.7)
@ico
def Intersect(i):
    i.solid(rect(4,17.5,17,11),7,'g',0); i.add(poly((1,20.5),(20.5,20.5),(31,10),(11.5,10)),'or',1); i.add(poly((4.6,18.9),(20,18.9),(26.8,12.1),(11.4,12.1)),'bF')
    i.solid(rect(4,4.5,17,5.2),7,'g',1.1)
@ico
def Picture(i):
    i.add(rect(3,5,26,22),'bT'); i.dot(22.4,11,2.9,'ye'); i.add(poly((3,27),(3,21),(11,11.4),(18.4,20.6),(21.6,17),(29,24.4),(29,27)),'bS'); i.add(poly((11.6,27),(21.6,17),(29,24.4),(29,27)),mix(i.c('bS'),i.c('bF'),.45))
@ico
def Trace(i):
    put(i,'Picture',0,-1.2,.68); q=[(14,28.5),(17,16),(28,13.5),(29,26)]; i.line(q,'ln',1.5,1,closed=True); nodes(i,*q)
@ico
def Select(i): i.add(poly((8,3),(8,25.4),(13.2,20.6),(16.9,29),(20.6,27.4),(17,19.2),(24.2,18.8)),'ln')
@ico
def Offset(i):
    i.line([(4,28),(4,12)]+arc(12,12,8,180,270,10)+[(28,4)],'ac',1.5); i.line([(12,28),(12,15)]+arc(15,15,3,180,270,6)+[(28,12)],w=1.5)
@ico
def SketchFillet(i): i.line([(5,28),(5,18)],w=1.5); i.line([(18,5),(28,5)],w=1.5); i.line(arc(18,18,13,180,270,20),'ac',1.7); nodes(i,(5,18),(18,5))
@ico
def Extend(i): i.line([(27,4),(27,28)],w=1.5); i.line([(3,16),(12.5,16)],w=1.5); i.arrow((14,16),(26,16),'ac',1.5,4.6)
@ico
def Honeycomb(i):
    for x,y in((9.4,9.5),(22.6,9.5),(16,20.9)): i.line(arc(x,y,6.5,30,390,6)[:-1],'ac' if y>12 else 'ln',1.5,closed=True)
@ico
def Delete(i): i.add(unary_union([LineString([(6,6),(26,26)]).buffer(1.9,cap_style=2),LineString([(26,6),(6,26)]).buffer(1.9,cap_style=2)]),'rd')
@ico
def LookAt(i):
    i.add(rect(8,8,16,16),'bF')
    for sx in(0,1):
        for sy in(0,1):
            f=lambda x,y:(32-x if sx else x,32-y if sy else y); i.line([f(3.5,10),f(3.5,3.5),f(10,3.5)],w=1.5)
    i.add(ring(16,16,3.6,2.1),'bS')
@ico
def Finish(i): i.add(circ(16,16,13),'gr'); i.line([(9.4,16.6),(14.2,21.4),(23,11.4)],'wh',2.8)
# sketch constraints: all red, so they stand apart from the drawing tools (pale red: what the constraint works on)
@ico
def Coincident(i): i.line([(4,27),(15,13)],'cp',1.7); i.line([(17.5,13),(28.5,27)],'cp',1.7); i.add(rect(12.4,6.6,7.6,7.6),'cr',1.2)
@ico
def HorizVert(i): i.line([(6,3.5),(6,22)],'cr',1.9); i.line([(10,26),(28.5,26)],'cr',1.9); i.add(rect(3.7,23.7,4.6,4.6),'cp')
@ico
def Perpendicular(i): i.line([(3.5,27),(28.5,27)],'cr',1.9); i.line([(16,26),(16,4)],'cr',1.9); i.line([(16,20.5),(22.5,20.5),(22.5,26.4)],'cp',1.3)
@ico
def Concentric(i): i.line(arc(16,16,12.5,0,360,60)[:-1],'cr',1.9,closed=True); i.line(arc(16,16,6,0,360,40)[:-1],'cr',1.9,closed=True)
@ico
def Midpoint(i): i.line([(3,25),(29,25)],'cp',1.7); i.line([(16,8.6),(23.4,21.4),(8.6,21.4)],'cr',1.9,closed=True)
@ico
def Collinear(i): i.line([(3,28.5),(12.6,18.9)],'cr',2); i.line([(19.4,12.6),(29,3)],'cr',2); i.dot(16,15.8,1.5,'cp')
@ico
def Symmetric(i):
    for y in(3,9.6,16.2,22.8): i.add(rect(15.3,y,1.4,4.6),'cp')
    for m in(1,-1): i.line([(16+m*12.5,8),(16+m*5,16),(16+m*12.5,24)],'cr',2)
def lock(i,k,shut=True):
    x=0 if shut else 7.6; i.line([(9.5+x,15.4),(9.5+x,10.4)]+arc(16+x,10.4,6.5,180,360,20)+[(22.5+x,15.4 if shut else 11.4)],k if k=='cr' else 'gS',2.2); i.add(rect(5.5,15,21,14),k); i.add(unary_union([circ(16,20.4,1.9),rect(15.2,20.4,1.6,5)]),'hl')
@ico
def Fix(i): lock(i,'cr')
@ico
def AutoConstrain(i):
    i.line([(4,27),(4,9),(17,9),(17,17),(28,17),(28,27)],'cp',1.7,closed=True)
    i.line([(9,22),(12.4,25.4),(20,15.6)],'cr',2.6,gap=1.4)
    i.add(poly((25,1.5),(26.6,5.9),(31,7.5),(26.6,9.1),(25,13.5),(23.4,9.1),(19,7.5),(23.4,5.9)),'ye',1)
@ico
def Lock(i): lock(i,'ye')
@ico
def Unlock(i): lock(i,'ye',False); i.items=[(affinity.translate(affinity.scale(g,.92,.92,origin=(0,16)),-3.4,0),c) for g,c in i.items]

# ---- assembling and moving -----------------------------------------------------------------------
@ico
def Insert(i): i.solid(rect(12.5,9.5,13.5,19),4.6,'g',0); i.arrow((1.5,19),(18.5,19),'gr',3.2,7.6,1.1,hw=.7)
@ico
def MakeComponent(i): i.solid(rect(2.5,17.5,10.5,11.5),4,'g',0); i.solid(rect(16,17.5,8,11.5),4,'b',1); i.plus(24,8)
@ico
def Hinge(i):
    for x,k in((2,'g'),(18.4,'b')):
        i.add(rect(x,6,11.6,20),k+'F')
        for y in(11,21): i.dot(x+(4 if k=='g' else 7.6),y,1.5,'hl')
    for j,k in enumerate('gbg'):
        q=rect(13.1,3.4+j*8.6,5.8,8); i.cut(q.buffer(.7))
        for t in range(6): i.items.append((rect(13.1+5.8*t/6,3.4+j*8.6,5.8-5.8*t/6,8),mix(i.c(k+'T'),i.c(k+'S'),t/5)))
@ico
def TurnJoint(i):
    i.solid(rect(2.5,23.5,20,5.5),6,'g',0,dy=5); cyl(i,8.6,14.5,14,6.5,'b',3.2,1); i.add(ell(15.6,14.5,2.6,1.2),'hl'); i.curve(arc(15.6,11.5,11.6,195,335,ry=8),'or',1.5,4.4)
@ico
def SliderJoint(i): i.solid(rect(2,22.5,22,6.5),6,'g',0); i.solid(rect(4,11.5,9,8),5,'b',1); i.arrow((20.5,11.5),(30.5,11.5),'or',1.7,4.8)
@ico
def Explode(i):
    i.solid(rect(10.5,13,8.4,8.4),3.2,'b',0)
    for a,b in(((8.5,10),(2.5,4)),((23.6,8.6),(29.5,2.7)),((8.5,23.4),(2.5,29.4)),((23.5,23.4),(29.5,29.4))): i.arrow(a,b,'or',1.6,4.6)
@ico
def Collide(i): i.add(poly((16,3),(30.5,28.5),(1.5,28.5)).buffer(-1.2).buffer(1.2),'rd'); i.add(poly((14.4,11.4),(17.6,11.4),(17,20.4),(15,20.4)),'wh'); i.dot(16,24,1.7,'wh')
@ico
def Motion(i):
    i.solid(rect(2,25.5,21,3.5),4.6,'g',0); a=affinity.rotate(rect(9,3,6,22),32,origin=(9,22)); i.solid(a,3,'b',1); i.dot(8.6,22.4,1.6,'hl'); i.curve(arc(9,24,20.4,-42,-12),'or',1.5,4.4)
@ico
def Play(i): i.add(poly((8,4),(28,16),(8,28)),'gr')
@ico
def Gravity(i): i.solid(rect(7.5,7,12,9),4.6,'b',0); i.arrow((16,18),(16,27),'or',2,5); i.add(rect(3,28.4,26,1.7),'gF')
@ico
def Stress(i):
    i.add(rect(2,7,3.4,22),'gS'); f=lambda x:14.5+(x-5.4)**2*.0095; N=20; cs=['e9707b','f2ab63','f5cf72','63df8b','7ec8fb']
    for j in range(N):
        x=6+22.5*j/N; X=[x+(28.5-x)*q/12 for q in range(13)]; t=j/(N-1)*4; q=min(3,int(t)); i.items.append((Polygon([(a,f(a)) for a in X]+[(a,f(a)+6.4) for a in X[::-1]]),mix(cs[q],cs[q+1],t-q)))
    i.arrow((26,3),(26,16),'ln',1.7,5,.8)
@ico
def Folder(i): i.add(poly((3,6),(12.4,6),(15,9.4),(29,9.4),(29,12),(3,12)),'gS'); i.add(rect(3,12.8,26,13.7),'gF')

# ---- sheet metal ---------------------------------------------------------------------------------
@ico
def Sheet(i): i.solid(poly((2,20),(20,20),(20,22),(2,22)),10,'b',0,dy=9)
@ico
def Flange(i): i.solid(poly((3,26),(17.4,26),(17.4,28.4),(3,28.4)),8.5,'g',0); i.solid(poly((18.3,12),(20.7,12),(20.7,28.4),(18.3,28.4)),8.5,'b',.0) 
@ico
def Bend(i):
    i.solid(poly((2,25.6),(12.5,25.6),(12.5,28.4),(2,28.4)),8.5,'g',0)
    i.solid(poly((13.6,25.6),(20,19.2),(22,21.2),(14.8,28.4),(13.6,28.4)),8.5,'b',0)
    i.curve(arc(15,24,18,-62,-108),'or',1.5,4.4)
@ico
def Hem(i):
    i.solid(poly((3,25.6),(20,25.6),(20,28.4),(3,28.4)),8.5,'g',0)
    i.add(poly(*(arc(20,24.2,4.2,-90,90,14)+arc(20,24.2,1.4,90,-90,14))),'bS'); i.solid(poly((9.5,20),(20,20),(20,22.8),(9.5,22.8)),8.5,'b',0)
@ico
def ContourFlange(i):  # a wall with two corners in it
    i.solid(poly((2,26),(11,26),(11,28.4),(2,28.4)),8.5,'g',0); i.solid(poly((12,18),(12,28.4),(14.4,28.4),(14.4,20.4),(20.6,20.4),(20.6,11),(18.2,11),(18.2,18)),8.5,'b',0)
@ico
def ToSheet(i):  # a solid box becomes bent sheet
    i.solid(rect(2,4,8,8),3.5,'g',0); i.curve(arc(9,22,13.5,-62,-24),'or',1.5,4.4)
    i.solid(poly((4,20),(6.4,20),(6.4,26.6),(18.6,26.6),(18.6,20),(21,20),(21,29),(4,29)),7,'b',1)
@ico
def Refold(i):
    i.add(rect(3,25.4,13.4,3.6),'gF'); i.add(rect(13.4,5,3.4,20.4),'bF'); i.add(rect(18.6,25.4,10.4,3.6),'bS')
    i.curve(arc(16,24,14.5,-12,-66),'or',1.5,4.4)
@ico
def FlatPattern(i):
    i.add(poly((9,3),(23,3),(23,9),(29,9),(29,23),(23,23),(23,29),(9,29),(9,23),(3,23),(3,9),(9,9)),'gF'); i.add(rect(9,9,14,14),'bF')
    for a,b in(((9,9),(23,9)),((9,23),(23,23)),((9,9),(9,23)),((23,9),(23,23))): i.line([a,b],'or',1.3)
@ico
def Unfold(i):
    i.add(rect(3,25.4,12.3,3.6),'gF'); i.add(rect(16.7,25.4,12.3,3.6),'bF'); i.add(rect(13.4,5,3,18.8),'bS')
    i.curve(arc(16,24,15.5,-66,-12),'or',1.5,4.4)

# ---- files ---------------------------------------------------------------------------------------
@ico
def Export3mf(i): i.solid(rect(2.5,15,13.5,14),5,'b',0); i.arrow((27,22),(27,4),'gr',3,7.2,hw=.72)
def steps(i): i.solid(poly((2.5,15.5),(9,15.5),(9,22),(16,22),(16,29),(2.5,29)),5,'b',0)
@ico
def ExportStep(i): steps(i); i.arrow((27,20),(27,3),'gr',3,7.2,hw=.72)
@ico
def InsertStep(i): steps(i); i.arrow((26,2.5),(26,19.5),'or',3,7.2,.9,hw=.72)
@ico
def PrintBed(i): i.solid(poly((2,26.4),(21,26.4),(21,28.6),(2,28.6)),9.5,'g',0,dy=9); i.solid(rect(6,16.6,5.6,6.4),3,'b',.8); i.solid(rect(17,11.6,6,8.4),3,'b',.8)
@ico
def FileDxf(i):
    page(i); i.line([(11,25),(11,14),(16,14)]+arc(16,19.5,5.5,-90,90,14)+[(16,25)],'bS',1.7,closed=True)
@ico
def FilePdf(i): page(i); i.add(rect(6,12.6,20,7),'rd'); bars(i,10,(22,25),(12,8))
@ico
def Film(i):
    g=rect(2.5,5,27,22)
    for y in(7,12.1,17.2,22.3):
        for x in(4.1,25.1): g=g.difference(rect(x,y,2.8,2.7))
    i.add(g,'gF'); i.add(rect(8.6,7.6,14.8,16.8),'hl'); i.add(poly((12.6,10.6),(21.4,16),(12.6,21.4)),'bF')

# ---- render --------------------------------------------------------------------------------------
@ico
def Bulb(i):
    i.add(unary_union([circ(16,12.4,9.4),poly((9,18.6),(23,18.6),(20.4,23),(11.6,23))]),'ye'); i.add(LineString(arc(16,12.4,6.2,190,262,10)).buffer(.8),'wh'); i.add(rect(11.6,24.2,8.8,2),'gF'); i.add(poly((12,27.2),(20,27.2),(18.4,29.8),(13.6,29.8)),'gS')
@ico
def Plane(i): sheet(i,2.5,24.5,'or',w=17.5,d=9.5,h=16)
@ico
def FloorReflection(i):
    i.solid(rect(8,8,11.5,9),4.6,'b',0); i.add(rect(2,18.2,28,1.3),'gF')
    for j in range(5): a=20.6+j*1.9; i.add(poly((8,a),(19.5,a),(24.1,a-0),(24.1-j*.9,a+1.2),(8,a+1.2)),mix(i.c('bS'),'3c4652' if i.st=='dark' else 'e4e7ea',.25+j*.16))
def mat(i,lo,mid,hi):
    n=9
    for j in range(n): t=j/(n-1); i.items.append((circ(16-4.4*t,16-5*t,13*(1-.82*t)),mix(lo,mid,min(1,t*1.8)) if t<.6 else mix(mid,hi,(t-.55)*2.2)))
@ico
def MatPlastic(i): mat(i,'a83842','e9707b','ffd9dc')
@ico
def MatMetal(i):
    mat(i,'7f8790','c3c8ce','fafbfc'); C=circ(16,16,13)
    for k in range(-5,6): i.items.append((rect(2,16+k*2.3,28,.55).intersection(C),mix('8f979f','c3c8ce',.35)))
@ico
def MatChrome(i):
    C=circ(16,16,13)
    for j in range(6): i.items.append((C.intersection(rect(3,3+j*2.3,26,30)),mix('5fa8dd','e6f4ff',j/5)))
    i.items.append((C.intersection(poly((3,16.6),(16,15.2),(29,16.6),(29,29),(3,29))),'39424d'))
    for j in range(5): i.items.append((C.intersection(poly((2,19+j*2),(16,17.6+j*2.2),(30,19+j*2),(30,30),(2,30))),mix('59636f','d7d9dc',j/4)))
    i.items.append((ell(10.8,8.6,3,1.8),'ffffff'))
@ico
def MatWood(i):
    C=circ(16,16,13); mat(i,'9a6532','cf9554','e9bd84')
    for q in(3,6,9,12.4,16): i.items.append((LineString(arc(11,18,q,0,360,50,ry=q*1.25)).buffer(.5).intersection(C),'8f5b2b'))
@ico
def MatGlass(i): i.add(ring(16,16,13,11.4),'bF'); i.line(arc(16,16,8.4,185,262),'ln',1.7); i.line(arc(16,16,8.4,15,75),'bS',1.7)
@ico
def Refine(i):
    i.add(unary_union([rect(3+j*2.4,24-j*5,12.4-j*2.4,5+j*5) for j in range(5)]),'gF')
    i.add(Polygon([(17,29),(17,5.6)]+arc(5.5,29,23.4,-61,0,20)),'bF')
@ico
def Render(i):
    i.add(poly((2,25.6),(9,19),(30,19),(23.5,28.6),(2,28.6)),'gS'); i.add(ell(20,24,7,2.2),'hl'); ball(i,13,14.6,10,'b',.9); i.dot(26.4,6.4,3.4,'ye')

# ---- drawings ------------------------------------------------------------------------------------
@ico
def Drawing(i):
    i.add(rect(2.5,5,27,22),'gT'); 
    for x,y,w,h in((5.8,8,9,6),(5.8,17.4,9,6),(18.4,8,7.4,6)): i.line([(x,y),(x+w,y),(x+w,y+h),(x,y+h)],'bS',1.4,closed=True)
    i.add(rect(17.6,18.6,11.9,8.4),'bF'); i.add(rect(17.6,22.3,11.9,1),'gT')
@ico
def AutoDims(i):
    i.add(rect(11,3,18,16),'gF'); i.dot(20,11,3.6,'hl'); i.arrow((11,26),(29,26),'ac',1.4,4.2,both=True); i.arrow((4.5,3),(4.5,19),'ac',1.4,4.2,both=True)
@ico
def Leader(i):
    i.line([(20,8),(15.5,8),(12,13)],'ac',1.5); i.arrow((15.5,8),(4,25),'ac',1.5,5); bars(i,21.5,(4,7.4,10.8),(8,8,5),'ln',1.5); i.add(rect(8.5,25.5,20.5,3.5),'gF')
@ico
def DetailView(i):
    i.add(poly((2.5,17),(13,17),(13,29),(2.5,29)),'gF'); i.add(ring(12.6,18,4.6,3.2),'or',.7)
    C=circ(21.4,10.4,7.8); i.cut(circ(21.4,10.4,10.2)); i.add(C,'hl'); i.add(C.intersection(rect(10,9,12.6,20)),'gF'); i.add(ring(21.4,10.4,9.3,7.8),'or')
@ico
def PartsList(i):
    i.add(rect(3,4.5,26,23),'gT'); i.add(rect(3,22,26,5.5),'bF')
    for y in(10,15.8): i.add(rect(3,y,26,1),'gS')
    i.add(rect(10.4,4.5,1,17.5),'gS')
    for y,w in((6.6,13),(12.4,9),(18.2,11)): i.dot(6.7,y+.8,1.6,'or'); i.add(rect(13.6,y,w,1.5),'dk')
@ico
def Balloon(i):
    i.solid(rect(2.5,18.5,12,10),4,'g',0); i.line([(9,23),(18.6,13.6)],'or',1.5,.6); i.dot(9,23,1.9,'or'); i.dot(22,10,7.6,'bF',1); i.add(poly((19,8.4),(22,5.4),(23.8,5.4),(23.8,14.6),(21.7,14.6),(21.7,8.3),(20.1,9.8)),'hl')
@ico
def AutoBalloons(i):
    i.solid(rect(10,13.6,9.4,7),3.4,'g',0)
    for x,y,a in((5.6,6,(12,16)),(26.4,6,(20,16)),(16,27,(16,18))): i.line([a,(x,y)],'or',1.3,.5); i.dot(x,y,4.4,'bF',.9); i.dot(x,y,1.4,'hl')
def cone(i,m):
    f=lambda x:x if m else 32-x
    i.line(arc(f(9),16,6.6,0,360,40)[:-1],w=1.5,closed=True); i.line(arc(f(9),16,3,0,360,30)[:-1],w=1.5,closed=True); i.line([(f(18.6),13),(f(29.4),9.4),(f(29.4),22.6),(f(18.6),19)],'ac',1.5,closed=True)
@ico
def FirstAngle(i): cone(i,1)
@ico
def ThirdAngle(i): cone(i,0)

# ---- view ----------------------------------------------------------------------------------------
@ico
def Orbit(i): i.curve(arc(16,16,11.5,200,328,24),w=1.6,h=5); i.curve(arc(16,16,11.5,20,148,24),w=1.6,h=5); i.dot(16,16,2.6,'ac')
def lens(i,p):
    i.add(ring(13.5,13.5,9.8,8.1),'ln'); i.line([(20.6,20.6),(28.6,28.6)],w=2.6); g=[rect(9,12.7,9,1.7)]+([rect(12.65,9,1.7,9)] if p else []); i.add(unary_union(g),'ac')
@ico
def ZoomIn(i): lens(i,1)
@ico
def ZoomOut(i): lens(i,0)
@ico
def Fit(i):
    for sx in(0,1):
        for sy in(0,1):
            f=lambda x,y:(32-x if sx else x,32-y if sy else y); i.line([f(3.2,10),f(3.2,3.2),f(10,3.2)],w=1.5)
    i.solid(rect(8.4,12.4,11.2,11.2),4,'b',0)
@ico
def Home(i): i.add(poly((7,15.6),(16,7.8),(25,15.6),(25,28),(19,28),(19,19.5),(13,19.5),(13,28),(7,28)),'gF'); i.add(poly((16,3),(30.4,15.6),(28.4,17.8),(16,7),(3.6,17.8),(1.6,15.6)),'bF',.7)
@ico
def Grid(i):
    for q in(4.5,12.15,19.85,27.5): i.line([(q,3.8),(q,28.2)],w=1.3); i.line([(3.8,q),(28.2,q)],w=1.3)
def wire(i,hid):
    i.line([(4,10.5),(21,10.5),(21,28),(4,28)],w=1.5,closed=True); i.line([(4,10.5),(11,4),(28,4),(28,21.5),(21,28)],w=1.5); i.line([(21,10.5),(28,4)],w=1.5)
    if hid:
        for a,b in(((11,7),(11,21.5)),((11,21.5),(26,21.5)),((11,21.5),(5,27.1))):
            n=4
            for k in range(n): f=lambda t:(a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t); i.line([f(k/n),f((k+.55)/n)],'ac',1.2)
@ico
def Edges(i):
    i.solid(rect(4,10.5,17,17.5),7,'g',0,dy=6.5); i.items=[(g,mix(c,'3c4652' if i.st=='dark' else 'ffffff',.55)) for g,c in i.items]; wire(i,0)
@ico
def XRay(i): wire(i,1)
@ico
def Ortho(i):
    for y in(7,16,25): i.line([(3.5,y),(13,y)],w=1.6)
    for d in(-1,0,1): i.line([(18.5,16+d*9),(28.5,16+d*2.6)],'ac',1.6)
def eye(i):
    A=circ(16,25.6,16.2,90).intersection(circ(16,6.4,16.2,90)); i.add(A.difference(A.buffer(-1.6)),'ln'); i.dot(16,16,3.6,'ln')
@ico
def Eye(i): eye(i)
@ico
def EyeOff(i): eye(i); i.line([(6,26),(26,6)],w=1.7,gap=1.1)

# ---- kinds of hole and move ----------------------------------------------------------------------
@ico
def HoleSimple(i): i.add(rect(4,6,8,20),'ln'); i.add(rect(20,6,8,20),'ln')
@ico
def HoleBore(i): g=poly((3,6),(8,6),(8,14),(12.6,14),(12.6,26),(3,26)); i.add(g,'ln'); i.add(affinity.scale(g,-1,1,origin=(16,0)),'ln')
@ico
def HoleSink(i): g=poly((3,6),(5,6),(12.6,14.6),(12.6,26),(3,26)); i.add(g,'ln'); i.add(affinity.scale(g,-1,1,origin=(16,0)),'ln')
@ico
def TipFlat(i): i.add(poly((4,5),(11,5),(11,19),(21,19),(21,5),(28,5),(28,27),(4,27)),'ln')
@ico
def TipAngled(i): i.add(poly((4,5),(11,5),(11,15.5),(16,20.5),(21,15.5),(21,5),(28,5),(28,27),(4,27)),'ln')
@ico
def MoveAlong(i): i.arrow((2.5,16),(29.5,16),w=2,h=7)
@ico
def MoveTurn(i): i.curve(arc(16,17,10.6,-60,215,40),w=2,h=6.5)
@ico
def MovePoints(i):
    i.dot(6,26,3.6,'ln'); i.dot(26,6,3.6,'ln')
    for k in range(4): t=.2+k*.17; i.line([(6+20*t,26-20*t),(6+20*(t+.095),26-20*(t+.095))],w=1.7)

# ---- home and projects ---------------------------------------------------------------------------
def fold(i): i.add(poly((3,6),(12.4,6),(15,9.4),(29,9.4),(29,12),(3,12)),'bS'); i.add(rect(3,12.8,26,13.7),'bF')
@ico
def ProjectFolder(i): fold(i)
@ico
def NewProject(i): fold(i); i.plus(25,24.5)
@ico
def NewModel(i): i.solid(rect(3,9.5,16.5,17.5),6,'g',0); i.plus(24.5,24.5)
@ico
def Note(i): page(i); bars(i,10,(13.6,18,22.4),(12,12,7.5))
@ico
def NewNote(i): page(i); bars(i,10,(13.6,18,22.4),(12,12,7.5)); i.plus(25,25)
@ico
def Docs(i):
    i.add(poly((3,5),(15.2,8),(15.2,28),(3,25)),'bF'); i.add(poly((29,5),(16.8,8),(16.8,28),(29,25)),'gT')
    for k in range(3): i.line([(19.4,13+k*4.6),(26.4,11.3+k*4.6)],'gS',1.5)
@ico
def Clip(i): i.line([(22.5,8),(22.5,21)]+arc(16,21.5,6.5,0,180,16)+[(9.5,9)]+arc(14,8,4.5,180,360,14)+[(18.5,20)]+arc(16,20.4,2.5,0,180,10)+[(13.5,10.5)],w=1.8)
@ico
def Star(i): i.add(poly(*[(16+(13.6 if k%2==0 else 5.6)*math.cos(math.radians(k*36-90)),17+(13.6 if k%2==0 else 5.6)*math.sin(math.radians(k*36-90))) for k in range(10)]),'ye')
@ico
def Computer(i): i.add(rect(2.5,4.5,27,18.5),'gF'); i.add(rect(4.6,6.6,22.8,14.3),'bF'); i.add(poly((13,24),(19,24),(20,27),(12,27)),'gS'); i.add(rect(9,27,14,2),'gF')
@ico
def List(i):
    for k in range(3): i.add(rect(3.5,4.6+k*8.6,5.6,5.6),'ac'); i.add(rect(12.5,6.4+k*8.6,16,2),'ln')
@ico
def Bullets(i):
    for k in range(3): i.dot(6,7.4+k*8.6,2.3,'ac'); i.add(rect(12.5,6.4+k*8.6,16,2),'ln')
@ico
def Check(i): i.line([(4.5,4.5),(27.5,4.5),(27.5,27.5),(4.5,27.5)],w=1.7,closed=True); i.line([(9.6,16.4),(14.2,21),(22.8,11)],'gr',3)
@ico
def Sort(i): i.arrow((10,28),(10,4),w=2,h=7); i.arrow((22,4),(22,28),w=2,h=7)
@ico
def Bin(i):
    i.add(rect(12,2.8,8,2.6),'gF'); i.add(rect(4.5,5.4,23,3.4),'gF'); i.add(poly((6.6,10),(25.4,10),(23.8,29.4),(8.2,29.4)),'gF')
    for x in(11.6,15.3,19): i.add(rect(x,13.4,1.5,12.6),'dk')
@ico
def Restore(i): i.curve(arc(16.5,17,10.8,140,-150,44),w=2.2,h=6.5)
@ico
def Rename(i): a=lambda g:affinity.rotate(g,45,origin=(16,16)); i.add(a(rect(12.8,6.6,6.4,16.6)),'bF'); i.add(a(rect(17,6.6,2.2,16.6)),'bS'); i.add(a(rect(12.8,1.4,6.4,4.2)),'rd'); i.add(a(poly((12.8,24.2),(19.2,24.2),(16,31))),'ye')
@ico
def Copy(i): i.add(rect(4,3.5,16,20),'gS'); i.add(rect(10.5,8.5,17,20.5),'gT',1.1); bars(i,14,(13,17.4,21.8),(10,10,6))
@ico
def OpenOutside(i): i.line([(14,6.5),(5,6.5),(5,27),(25.5,27),(25.5,18)],w=1.8); i.arrow((13.5,18.5),(28.5,3.5),'ac',2.2,7,hw=.62)
def between(i,n): i.add(rect(3,2.6,26,1.8),'gS'); i.add(rect(3,27.6,17,1.8),'gS'); put(i,n,4.6,5.2,.67); 
@ico
def AddPicture(i): between(i,'Picture'); i.plus(25,25,4.6,3)
@ico
def AddModel(i): between(i,'Body'); i.plus(25,25,4.6,3)
@ico
def AddDrawing(i): between(i,'Drawing'); i.plus(25,25,4.6,3)

# ---- drawing sheets ------------------------------------------------------------------------------
def dash(i,p,q,k='or',w=1.5,on=4,off=1.8,dot=1.4):       # a chain line: long, dot, long
    L=math.hypot(q[0]-p[0],q[1]-p[1]); u=((q[0]-p[0])/L,(q[1]-p[1])/L); t=0; n=0
    while t<L-.3:
        l=min(on if n%2==0 else dot,L-t); i.line([(p[0]+u[0]*t,p[1]+u[1]*t),(p[0]+u[0]*(t+l),p[1]+u[1]*(t+l))],k,w); t+=l+off; n+=1
def ell_shape(x=3,y=9,s=1): return poly((x,y),(x+7*s,y),(x+7*s,y+9*s),(x+17*s,y+9*s),(x+17*s,y+17*s),(x,y+17*s))
@ico
def BaseView(i):
    page(i,3,3,26,26,6); i.add(poly((8,11),(14,11),(14,16.5),(23.5,16.5),(23.5,24),(8,24)),'bF')
@ico
def ProjectedView(i):
    i.add(poly((2.5,4),(8,4),(8,8.6),(14,8.6),(14,14.5),(2.5,14.5)),'gF'); i.add(poly((20.5,4),(29.5,4),(29.5,14.5),(20.5,14.5)),'bF'); i.add(rect(20.5,8.4,9,1.1),'bS')
    i.add(rect(2.5,20.5,11.5,8.5),'bF'); i.add(rect(7.6,20.5,1.1,8.5),'bS'); i.arrow((14.8,9.2),(20.2,9.2),'or',1.4,3.4); i.arrow((8.2,15),(8.2,20.2),'or',1.4,3.4)
@ico
def TurnView(i):
    i.add(affinity.rotate(poly((9,13),(14,13),(14,18.5),(23,18.5),(23,25),(9,25)),-20,origin=(16,19)),'bF'); i.curve(arc(16,18,14,-150,-42,24),'or',1.7,5)
@ico
def CentreLine(i):
    i.line([(3,7),(29,7)],w=1.7); i.line([(3,25),(29,25)],w=1.7); dash(i,(2,16),(30,16),'or',1.8,7,2,1.8)
@ico
def CentreMark(i):
    i.line(arc(16,16,9.5,0,360,60)[:-1],w=1.7,closed=True)
    for a,b in(((16,2),(16,10.5)),((16,13.4),(16,18.6)),((16,21.5),(16,30)),((2,16),(10.5,16)),((13.4,16),(18.6,16)),((21.5,16),(30,16))): i.line([a,b],'or',1.6)
@ico
def MarkPattern(i):
    for k in range(12): i.line(arc(16,16,10.5,k*30+4,k*30+20,5),'or',1.5)
    for a in(-90,30,150):
        x,y=16+10.5*math.cos(math.radians(a)),16+10.5*math.sin(math.radians(a)); i.cut(circ(x,y,4.6)); i.add(ring(x,y,3.7,2.2),'ln')
    i.line([(13,16),(19,16)],'or',1.4); i.line([(16,13),(16,19)],'or',1.4)
@ico
def EdgeExtend(i):
    i.line(arc(17,15,9,180,90,14),'gS',1.4); i.line([(8,3),(8,15)],w=1.8); i.line([(17,24),(29,24)],w=1.8)
    i.line([(8,17),(8,24),(15,24)],'or',1.4); i.node(8,24,'or',2.1,.6)
@ico
def DimOrdinate(i):
    i.add(rect(3,18,26,11),'gF'); i.dot(3.8,28.2,2.6,'or',.8)
    for x,y in((9,11),(17,7),(26,3)): i.line([(x,17),(x,y)],'ac',1.5); i.node(x,18.4,'ln',1.3)
    i.line([(3.8,17),(3.8,14)],'ac',1.5)
@ico
def DimLinear(i):
    i.add(poly((3,29),(3,18),(29,24),(29,29)),'gF'); i.line([(3,16),(3,5)],w=1.4); i.line([(29,22),(29,5)],w=1.4); i.arrow((4,8.5),(28,8.5),'ac',1.5,4.4,both=True)
@ico
def DimAligned(i):
    i.add(poly((3,29),(29,16),(29,29)),'gF'); i.line([(1.8,26.6),(-.6+.4,21.4)],w=1.4); i.line([(28,13.6),(24.4,5.6)],w=1.4); i.arrow((2.6,20.8),(24.4,9.9),'ac',1.5,4.4,both=True)
@ico
def DimAngle(i):
    i.line([(27,3.5),(4,27),(30,27)],w=1.7); a=arc(4,27,17,-41,-4,20); i.line(a,'ac',1.6)
    i.add(poly((21,27),(18.4,21.6),(23,21.8)),'ac'); i.add(poly((16.2,14.6),(17.4,20.2),(20.2,17)),'ac')
@ico
def DimRadius(i):
    i.line([(5,29),(5,20)]+arc(20,20,15,180,270,20)+[(29,5)],w=1.7); i.arrow((21.5,21.5),(9.6,9.6),'ac',1.6,5); i.dot(21.5,21.5,1.9,'ac')
@ico
def DimDiameter(i):
    i.line(arc(16,16,12,0,360,60)[:-1],w=1.7,closed=True); i.arrow((8,24),(24,8),'ac',1.6,5,both=True)
@ico
def HoleNote(i):
    i.add(ell(11.5,21.5,9.5,7.6),'gT'); i.add(ell(11.5,21.5,6,4.8),'dk'); i.line([(15.5,16.5),(20,8.5),(30,8.5)],'ac',1.5); i.arrow((19.6,9.2),(15,17.4),'ac',1.5,4.4)
    i.line([(22.4,2),(22.4,6.2)],w=1.4); i.line([(22.4,2),(24.6,4.4),(26.8,2),(26.8,6.2)],w=1.4); i.line([(23,12),(23,15.4),(28.6,15.4),(28.6,12)],w=1.4)
@ico
def Weld(i):
    i.add(rect(3,24.5,26,5),'gF'); i.add(rect(3,11,5,13.5),'gT'); i.add(poly((8,24.5),(8,17),(15.5,24.5)),'or')
    i.arrow((18,10.5),(12.6,18.6),'ac',1.5,4.2); i.line([(17.6,11),(18.6,9.6),(30,9.6)],'ac',1.5); i.line([(21.5,9.6),(21.5,3),(28,9.6)],w=1.5)
@ico
def DimBaseline(i):
    i.line([(4,3),(4,29)],'or',1.7)
    for x,y in((12,24.5),(20,16),(28.5,7.5)): i.line([(x,y-3.5),(x,29)],w=1.2); i.arrow((5,y),(x-.7,y),'ac',1.4,3.8)
@ico
def DimChain(i):
    for x in(3.4,12,20,28.6): i.line([(x,8),(x,27)],w=1.3)
    for a,b in((3.8,11.6),(12.4,19.6),(20.4,28.2)): i.arrow((a,14),(b,14),'ac',1.3,2.9,both=True)
@ico
def BreakView(i):
    i.add(poly((2,9),(12.6,9),(9.6,14),(13.6,18),(10.6,23),(2,23)),'gF'); i.add(poly((30,9),(20.6,9),(17.6,14),(21.6,18),(18.6,23),(30,23)),'gF')
    for x in(12.6,20.6): i.line([(x+1.3,4),(x,9),(x-3,14),(x+1,18),(x-2,23),(x-3.3,28)],'or',1.6)
@ico
def DimGap(i):
    i.line([(16,3),(16,29)],w=1.5); i.line([(2,16),(11.5,16)],'ac',1.8); i.line([(20.5,16),(30,16)],'ac',1.8)
    for x in(12.2,19.8): i.line([(x,12.6),(x,19.4)],'or',1.6)
@ico
def MarkAll(i):
    for x,y,r in((9.5,10,5),(23.5,8.5,3.6),(20.5,22.5,6)):
        i.line(arc(x,y,r,0,360,40)[:-1],w=1.5,closed=True); i.line([(x-r-2.4,y),(x+r+2.4,y)],'or',1.2); i.line([(x,y-r-2.4),(x,y+r+2.4)],'or',1.2)
@ico
def DimArrange(i):
    i.add(rect(6,22,20,7),'gF')
    for y,a,b in((4.5,3,29),(10.5,6.5,25.5),(16.5,10.5,21.5)): i.arrow((a,y),(b,y),'ac',1.4,3.8,both=True); i.line([(a-.6,y-2.4),(a-.6,y+2.4)],w=1.2); i.line([(b+.6,y-2.4),(b+.6,y+2.4)],w=1.2)
@ico
def SurfaceTexture(i):
    i.line([(6,16),(12,26.5),(22.5,6),(30,6)],w=1.8); i.line([(6,16),(17.4,16)],w=1.6); i.line([(3,28.2),(29,28.2)],'ac',2)
@ico
def FeatureFrame(i):
    i.add(rect(2,9,28,14),'gT'); i.add(rect(2,9,10,14),'bF'); i.add(rect(12,9,1.2,14),'gS'); i.add(rect(21.5,9,1.2,14),'gS')
    i.line([(4,20),(10,20)],'dk',1.5); i.line([(7,20),(7,12)],'dk',1.5); i.add(rect(15,15.2,4.4,1.7),'dk'); i.line([(24,20),(26.3,12.4),(28.6,20)],'dk',1.3); i.line([(25,17.6),(27.6,17.6)],'dk',1.2)
@ico
def DatumSign(i):
    i.add(rect(8,2.5,16,14),'bF'); i.line([(12.2,14),(16,5),(19.8,14)],'hl',1.8); i.line([(13.6,11),(18.4,11)],'hl',1.6); i.line([(16,17),(16,22)],w=1.6); i.add(poly((11,28),(21,28),(16,21)),'or'); i.line([(3,29),(29,29)],w=1.6)
@ico
def HoleTable(i):
    i.add(rect(3,4.5,26,23),'gT'); i.add(rect(3,4.5,26,5.5),'bF')
    for y in(15.2,21): i.add(rect(3,y,26,1),'gS')
    i.add(rect(13,10,1,17.5),'gS')
    for y in(12.6,18.6,24.4): i.add(ring(8,y,2.1,.9),'dk'); i.add(rect(16.4,y-.8,9.4,1.5),'dk')
@ico
def BendTable(i):                      # a table, and a sheet that is bent
    i.add(rect(3,4.5,26,18),'gT'); i.add(rect(3,4.5,26,5.5),'bF'); i.add(rect(3,15.6,26,1),'gS'); i.add(rect(10,10,1,12.5),'gS')
    for y in(12.2,18.2): i.add(rect(5,y,3,1.5),'dk'); i.add(rect(13,y,12,1.5),'dk')
    i.add(poly((13,27),(25.5,27),(25.5,14.5),(29,14.5),(29,30.5),(13,30.5)),'or',1)
@ico
def Revisions(i):
    i.add(rect(3,4.5,26,18),'gT'); i.add(rect(3,4.5,26,5.5),'bF'); i.add(rect(3,15.6,26,1),'gS'); i.add(rect(10,10,1,12.5),'gS')
    for y in(12.2,18.2): i.add(rect(5,y,3,1.5),'dk'); i.add(rect(13,y,12,1.5),'dk')
    i.add(poly((23.5,16.5),(31,30),(16,30)),'or',1); i.add(rect(22.7,21.4,1.7,4.4),'hl'); i.add(rect(22.7,26.8,1.7,1.7),'hl')
@ico
def AlignBalloons(i):
    dash(i,(23,1.5),(23,30.5),'or',1.3,4,1.6,1.2)
    for y,x in((6,6),(16,3.5),(26,8)): i.line([(x,y+2.4),(18,y)],w=1.3); i.dot(x,y+2.4,1.6,'ln'); i.dot(23,y,4.2,'bF',1); i.dot(23,y,1.3,'hl')
@ico
def SheetSetup(i):
    page(i,3,2.5,22,26,6); i.add(rect(6.5,20,15,5.5),'bF'); bars(i,6.5,(8,11.4,14.8),(8,14,11),'gS',1.5)
    c=(24,23); t=unary_union([circ(*c,4.6)]+[affinity.rotate(rect(c[0]-1.4,c[1]-6.8,2.8,4),a,origin=c) for a in range(0,360,60)]); i.add(t.difference(circ(*c,1.9)),'or',1); i.cut(circ(*c,1.9))
@ico
def FileCsv(i):
    page(i); i.add(rect(9,14,14,11.5),'gr')
    for y in(17.4,21.2): i.add(rect(9,y,14,.9),'gT')
    i.add(rect(14.6,14,.9,11.5),'gT')
@ico
def Emboss(i):                         # a letter that stands out of a block
    i.solid(rect(2.5,8.5,21,20.5),5.5,'g',0)
    i.solid(poly((8,26),(11.4,13),(14.6,13),(18,26),(14.8,26),(14.2,23.2),(11.8,23.2),(11.2,26)),2.2,'b',.8)
@ico
def SplitFace(i):                      # one side of the front face
    i.solid(rect(3,8.5,20.5,20.5),5.5,'g',0); i.add(poly((3,8.5),(10,8.5),(16.5,29),(3,29)),'bF')
    i.line([(9.4,6.6),(17.1,30.9)],'or',1.5,.7)
@ico
def ReplaceFace(i):                    # the top goes up to a leaning plane
    i.solid(poly((3,20),(22,20),(22,29),(3,29)),5.5,'g',0)
    i.add(poly((3,12.4),(22,6.4),(27.5,.9),(8.5,6.9)),'bF')
    for x,y in((6.6,15.2),(16.6,12)): i.arrow((x,20.4),(x,y),w=1.5,h=3.8,gap=.7)
@ico
def Web(i):                            # walls across a tray
    i.solid(poly((2,13),(5,13),(5,26),(24,26),(24,13),(27,13),(27,29),(2,29)),3.4,'g',0)
    i.solid(rect(10,13,2.6,11.8),3.4,'b',.7); i.solid(rect(17,13,2.6,11.8),3.4,'b',.7)
@ico
def Bounding(i):                       # a part in a box of dashes
    cyl(i,8,14,11,13,'b',2.6,0)
    for a,b in(((3,9),(23,9)),((23,9),(23,29.5)),((23,29.5),(3,29.5)),((3,29.5),(3,9)),((3,9),(8.5,3)),((23,9),(28.5,3)),((8.5,3),(28.5,3)),((28.5,3),(28.5,23.5)),((28.5,23.5),(23,29.5))): dash(i,a,b,'or',1.4,3,1.7,.3)
@ico
def DeleteFace(i):
    i.solid(rect(3,8.5,20.5,20.5),5.5,'g',0); i.add(ell(13.2,18.8,5.6,5.6),'bF')
    i.line([(20.5,20.5),(30,30)],'rd',2.6,1.2); i.line([(30,20.5),(20.5,30)],'rd',2.6,1.2)
@ico
def Draft(i):
    i.add(poly((3,28.5),(29,28.5),(29,25.2),(3,25.2)),'gF'); i.add(poly((5,25.2),(20.5,25.2),(20.5,5),(11,5)),'gT'); i.add(poly((20.5,25.2),(27,25.2),(20.5,5)),'bF')
    i.line([(20.5,3),(20.5,25.2)],'or',1.3,.7)
@ico
def Thicken(i):
    i.add(poly(*(arc(16,27,12.5,180,360,26)+[(24.8,27)]+arc(16,27,8.8,360,180,26)+[(7.2,27)])),'gF')
    i.add(poly(*(arc(16,27,20,212,328,26)+arc(16,27,13.6,328,212,26))),'bF')
@ico
def CylinderJoint(i):
    i.solid(rect(2.5,23.5,20,5.5),6,'g',0,dy=5); cyl(i,8.6,11.5,11,9.5,'b',2.8,1); i.curve(arc(14.1,9.5,9.6,200,335,ry=6.4),'or',1.4,4); i.arrow((27.4,5.5),(27.4,20),'or',1.5,4.2,both=True)
@ico
def PinSlot(i):
    i.solid(rect(2,14,24,14),4,'g',0); i.add(unary_union([circ(8.5,21,3.4),rect(8.5,17.6,11,6.8),circ(19.5,21,3.4)]),'dk'); i.dot(11,21,3,'bF'); i.arrow((9,6.5),(24,6.5),'or',1.5,4.2,both=True)
@ico
def PlanarJoint(i):
    i.solid(rect(2,22.5,22,6.5),6,'g',0); i.solid(rect(9.5,13.5,8,6.5),4,'b',1); i.arrow((2.5,8),(13,8),'or',1.5,4.2,both=True); i.arrow((19.5,10.5),(28,2.5),'or',1.5,4.2,both=True)
@ico
def BallJoint(i):
    i.solid(rect(4,21.5,18,7.5),5,'g',0); i.solid(affinity.rotate(rect(15.2,1.5,3.4,12),28,origin=(15.5,15)),1,'b',0); i.dot(14.5,17,6.8,'bF'); i.dot(12.6,14.6,1.8,'hl')
@ico
def AsBuiltJoint(i):
    i.solid(rect(2.5,21.5,20,7.5),6,'g',0); cyl(i,10,7.5,11,12,'b',2.6,1); i.line([(21,7.5),(24.4,11),(30,3.6)],'gr',2.4,1)
@ico
def RigidGroup(i):
    i.solid(rect(2.5,17.5,10,11.5),3.6,'g',0); i.solid(rect(17,17.5,9,11.5),3.6,'b',1); i.line([(8,12.5),(8,6),(23,6),(23,12.5)],'or',2,1)
    i.dot(8,12.5,2.1,'or'); i.dot(23,12.5,2.1,'or')

@ico
def FillInside(i):  # what is inside a jar, as a solid
    i.add(poly((5,6),(8.4,6),(8.4,25.6),(23.6,25.6),(23.6,6),(27,6),(27,29),(5,29)),'gF'); i.add(rect(9.6,11,12.8,13.4),'bF'); i.add(ell(16,11,6.4,1.9),'bT'); i.add(rect(5,6,3.4,1.2),'gT'); i.add(rect(23.6,6,3.4,1.2),'gT')
@ico
def Decal(i):  # a picture on the front of a box
    i.solid(rect(3,9,20,20),5.5,'g',0); i.add(rect(6.5,12.5,13,13),'bF'); i.add(ell(10.6,16.4,1.9,1.9),'hl'); i.add(poly((7.6,24.4),(13.6,17.4),(18.4,24.4)),'hl')
@ico
def Focus(i):  # sharp in the middle of the corners of a viewfinder
    for x,y,u,v in((3,3,1,1),(29,3,-1,1),(3,29,1,-1),(29,29,-1,-1)): i.line([(x+7*u,y),(x,y),(x,y+7*v)],w=1.6)
    i.dot(16,16,6.6,'gF',0); i.dot(16,16,4.2,'bF',1); i.dot(16,16,1.4,'hl')
@ico
def Gallery(i):  # pictures on top of each other
    i.add(rect(9,3.5,20,15),'gS'); i.add(rect(6,7,20,15),'gF',1); i.add(rect(3,10.5,20,17),'gT',1); i.add(rect(5,12.5,16,13),'bF'); i.add(ell(9.4,16.4,1.8,1.8),'hl'); i.add(poly((6,24.6),(13.2,17),(20,24.6)),'hl')
@ico
def Capture(i):  # a camera
    i.add(poly((10,9),(12.4,5),(19.6,5),(22,9)),'gS'); i.add(rect(3,9,26,18),'gF'); i.add(rect(3,9,26,3),'gT'); i.dot(16,18.6,7,'gT',.8); i.dot(16,18.6,5.2,'bF'); i.dot(14.4,17,1.5,'hl'); i.add(rect(24,10.6,3,2.2),'or')

# ---- made for printing ---------------------------------------------------------------------------
@ico
def PrintCheck(i):
    i.solid(rect(3,20,17,9),5,'g',0); i.solid(rect(8.5,8,6,12),5,'g',0)
    i.dot(22.5,20.5,7,'gr',1.1); i.line([(19,20.8),(21.6,23.4),(26.2,17.8)],'wh',2)
@ico
def MakeRoom(i):
    i.add(poly((3,8),(9,8),(9,22),(23,22),(23,8),(29,8),(29,29),(3,29)),'gF'); i.add(rect(3,8,6,1.4),'gT'); i.add(rect(23,8,6,1.4),'gT')
    i.add(rect(11.6,3,8.8,16.4),'bF'); i.add(rect(11.6,3,8.8,1.4),'bT')
@ico
def PegCut(i):
    i.add(rect(3,20.5,26,8.5),'gF'); i.add(rect(3,20.5,26,1.4),'gT'); i.add(rect(3,3,26,8.5),'bF'); i.add(rect(3,3,26,1.4),'bT')
    for x in(9.5,22.5):
        i.add(rect(x-2.1,20,4.2,5.6),'dk'); i.add(rect(x-2.1,8.4,4.2,3.6),'dk'); i.add(rect(x-1.6,13,3.2,6.6),'or')
@ico
def FitTest(i):
    i.solid(rect(3,17,20,9),6,'g',0)
    for x,r in((8,1.6),(14.3,2.1),(21,2.6)): i.add(ell(x,14,r*1.25,r*.75),'dk')
    i.add(rect(12.2,2.5,4.2,9),'bF'); i.add(ell(14.3,2.6,2.1,1),'bT')
@ico
def HoleNut(i): g=poly((3,6),(7,6),(7,15),(12.6,15),(12.6,26),(3,26)); i.add(g,'ln'); i.add(affinity.scale(g,-1,1,origin=(16,0)),'ln'); i.line([(9.4,6.8),(9.4,12.6),(22.6,12.6),(22.6,6.8)],'ln',1.3)
def roofed(i,hole): i.add(rect(4,4,24,24).difference(hole),'ln')
@ico
def RoofRound(i): roofed(i,circ(16,17,6.6))
@ico
def RoofTear(i): roofed(i,unary_union([circ(16,18,6.2),poly((16,18-6.2*2**.5),(16-6.2*.7071,18-6.2*.7071),(16,18),(16+6.2*.7071,18-6.2*.7071))]))
@ico
def RoofFlat(i): roofed(i,unary_union([circ(16,17,6.6),poly((16-2.73,10.4),(16-6.6*.7071,17-6.6*.7071),(16,17),(16+6.6*.7071,17-6.6*.7071),(16+2.73,10.4))]))
