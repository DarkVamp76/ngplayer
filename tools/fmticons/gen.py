import math,json
COL=json.load(open(__import__('os').path.join(__import__('os').path.dirname(__file__),'cols.json')))
def tile(name,col,body):
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 128 128">
<defs>
<radialGradient id="bg" cx="50%" cy="30%" r="80%"><stop offset="0" stop-color="#1f2742"/><stop offset="1" stop-color="#090c18"/></radialGradient>
<radialGradient id="gl" cx="50%" cy="42%" r="55%"><stop offset="0" stop-color="{col}" stop-opacity=".30"/><stop offset="1" stop-color="{col}" stop-opacity="0"/></radialGradient>
<filter id="g" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="2.4" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>
</defs>
<rect x="2" y="2" width="124" height="124" rx="28" fill="url(#bg)" stroke="{col}" stroke-opacity=".45" stroke-width="1.6"/>
<rect x="2" y="2" width="124" height="124" rx="28" fill="url(#gl)"/>
<g fill="none" stroke="{col}" stroke-width="3" stroke-linecap="round" stroke-linejoin="round" filter="url(#g)">{body}</g>
<text x="64" y="115" text-anchor="middle" font-family="DejaVu Sans, Helvetica, Arial, sans-serif" font-weight="700" font-size="14" letter-spacing="2" fill="{col}">{name}</text>
</svg>'''
def dot(x,y,r,C): return f'<circle cx="{x}" cy="{y}" r="{r}" fill="{C}" stroke="none"/>'
def fillc(C,o=.12): return f'fill="{C}" fill-opacity="{o}"'
def chip(C,x=34,y=34,w=60,h=40,pins=7,vert=True):
    s=f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="4" {fillc(C,.12)}/>'
    if vert:
        step=w/(pins+1)
        for i in range(pins):
            px=x+step*(i+1); s+=f'<path d="M{px:.1f} {y-6} V{y} M{px:.1f} {y+h} V{y+h+6}" stroke-width="2.6"/>'
    s+=f'<path d="M{x} {y+8} a6 6 0 0 1 0 12" stroke-width="2"/>' if False else ''
    return s
def wave_pts(pts,sw=3): return f'<path d="M'+' L'.join(f'{a} {b}' for a,b in pts)+f'" stroke-width="{sw}"/>'
def sine(x0,x1,y,amp,cyc,n=48,fm=0):
    pts=[]
    for i in range(n+1):
        t=i/n; x=x0+(x1-x0)*t
        ph=2*math.pi*cyc*t+(fm*math.sin(2*math.pi*cyc*3*t) if fm else 0)
        pts.append(f'{x:.1f} {y-amp*math.sin(ph):.1f}')
    return 'M'+' L'.join(pts)
B={}
# --- the six already shown (MED redone as an octopus)
C=COL['MOD'];B['MOD']=f'''<path d="M30 24 H84 L98 38 V88 a4 4 0 0 1 -4 4 H34 a4 4 0 0 1 -4 -4 Z"/><rect x="44" y="24" width="34" height="19" rx="2" fill="{C}" fill-opacity=".35"/><rect x="68" y="28" width="6" height="11" rx="1" fill="#0b0e1a" stroke="none"/><rect x="38" y="54" width="52" height="30" rx="3" {fillc(C)} stroke-width="2"/><path d="M42 69 C46 56 50 56 54 69 S62 82 66 69 S74 56 78 69 S84 74 86 69" stroke-width="2.6"/>'''
C=COL['S3M'];B['S3M']=f'''<rect x="22" y="28" width="86" height="50" rx="5" {fillc(C,.10)}/><path d="M22 40 H12 V70 H22" stroke-width="2.6"/>{dot(17,48,2.5,C)}{dot(17,62,2.5,C)}<rect x="40" y="38" width="28" height="22" rx="2.5" fill="{C}" fill-opacity=".30" stroke-width="2.4"/><path d="M45 33 V38 M52 33 V38 M59 33 V38 M64 33 V38 M45 60 V65 M52 60 V65 M59 60 V65 M64 60 V65" stroke-width="2"/><circle cx="86" cy="50" r="7" stroke-width="2.4"/><path d="M76 66 H100 M76 71 H92" stroke-width="2"/><path d="M34 78 V90 M42 78 V90 M50 78 V90 M58 78 V90 M66 78 V90 M74 78 V90 M82 78 V90 M90 78 V90" stroke-width="3.4"/>'''
C=COL['XM'];B['XM']=f'''<path d="M22 44 C34 44 40 22 52 22 C62 22 64 40 78 40 H106" stroke-width="3"/>{dot(52,22,3.4,C)}{dot(78,40,3.4,C)}{dot(22,44,3.4,C)}<rect x="22" y="52" width="84" height="40" rx="3" {fillc(C,.08)} stroke-width="2.4"/><path d="M38.8 52 V92 M55.6 52 V92 M72.4 52 V92 M89.2 52 V92" stroke-width="2"/><g fill="{C}" stroke="none"><rect x="33" y="52" width="11" height="25" rx="1.5"/><rect x="50" y="52" width="11" height="25" rx="1.5"/><rect x="67" y="52" width="11" height="25" rx="1.5"/><rect x="84" y="52" width="11" height="25" rx="1.5"/></g>'''
C=COL['IT'];B['IT']=f'''<path d="M16 66 H104" stroke-opacity=".35" stroke-width="2"/><path d="M16 66 H52 L58 20 L63 92 L68 44 L72 80 L76 56 L80 72 L84 62 L88 69 L92 65 L96 66 H112" stroke-width="3"/><path d="M30 52 H98 M30 80 H98" stroke-opacity=".15" stroke-width="2"/>'''
C=COL['MIDI'];pins=''.join(dot(f'{64+22*math.cos(math.radians(a)):.1f}',f'{54-22*math.sin(math.radians(a)):.1f}',4.2,C) for a in (180,135,90,45,0))
B['MIDI']=f'''<path d="M34 54 a30 30 0 1 1 60 0 V70 a6 6 0 0 1 -6 6 H72 V82 H56 V76 H40 a6 6 0 0 1 -6 -6 Z" {fillc(C,.10)}/><path d="M50 88 H78" stroke-width="3"/>{pins}'''
# octopus: round head, 8 short arms in two waves
C=COL['MED'];B['MED']=f'''<path d="M36 56 C34 30 94 30 92 56 C92 62 86 64 80 62 H48 C42 64 36 62 36 56 Z" {fillc(C,.14)}/>{dot(54,46,3.6,C)}{dot(74,46,3.6,C)}<path d="M42 64 C36 74 44 78 38 88 M52 64 C48 76 56 80 50 90 M62 64 C60 76 66 80 62 91 M70 64 C72 76 66 80 74 91 M78 64 C84 76 76 80 82 90 M86 62 C94 72 86 78 92 86" stroke-width="2.8"/>'''
# --- the others
C=COL['STM'];B['STM']=f'''<path d="M26 54 H38 L56 38 V84 L38 68 H26 Z" {fillc(C,.2)}/><path d="M66 48 L74 56 L66 64 M78 40 L90 56 L78 72 M90 34 L108 56 L90 78" stroke-width="2.8"/>'''
C=COL['PTM'];B['PTM']=f'''<path d="{sine(20,108,38,9,2)}" stroke-width="2.8"/><path d="{sine(20,108,58,9,3)}" stroke-width="2.8" stroke-opacity=".8"/><path d="{sine(20,108,78,9,1.5)}" stroke-width="2.8" stroke-opacity=".6"/>'''
C=COL['ULT'];B['ULT']=f'''<rect x="22" y="30" width="84" height="52" rx="6" {fillc(C,.10)}/><path d="M70 36 L50 62 H64 L56 82 L82 52 H66 Z" fill="{C}" fill-opacity=".30" stroke-width="2.6"/><path d="M34 82 V92 M42 82 V92 M50 82 V92 M58 82 V92 M66 82 V92 M74 82 V92" stroke-width="3.2"/>'''
C=COL['669'];B['669']=f'''<circle cx="64" cy="54" r="32" {fillc(C,.08)}/><path d="M64 22 C46 22 46 54 64 54 C82 54 82 86 64 86" stroke-width="3"/><circle cx="55" cy="38" r="4" fill="{C}" stroke="none"/><circle cx="73" cy="70" r="4" fill="{C}" stroke="none"/>'''
C=COL['MTM'];B['MTM']=f'''<path d="M22 32 H106 M22 50 H106 M22 68 H106 M22 86 H106" stroke-opacity=".3" stroke-width="2"/><rect x="26" y="26" width="26" height="12" rx="3" fill="{C}" fill-opacity=".5"/><rect x="58" y="44" width="38" height="12" rx="3" fill="{C}" fill-opacity=".5"/><rect x="34" y="62" width="30" height="12" rx="3" fill="{C}" fill-opacity=".5"/><rect x="70" y="80" width="28" height="12" rx="3" fill="{C}" fill-opacity=".5"/>'''
C=COL['PSM'];B['PSM']=f'''<path d="M50 78 V50" stroke-width="5"/><circle cx="50" cy="42" r="9" fill="{C}" fill-opacity=".35"/><rect x="26" y="76" width="76" height="16" rx="6" {fillc(C,.15)}/><circle cx="84" cy="62" r="7" {fillc(C,.35)}/><circle cx="100" cy="52" r="7" {fillc(C,.35)}/>'''
C=COL['FAR'];ring=''.join(dot(f'{64+28*math.cos(math.radians(a)):.1f}',f'{54+28*math.sin(math.radians(a)):.1f}',5.5,C) for a in range(0,360,45))
B['FAR']=f'''<circle cx="64" cy="54" r="28" stroke-width="2.4" stroke-opacity=".6"/>{ring}<path d="M58 62 V44 L72 40 V58" stroke-width="2.6"/><circle cx="55" cy="63" r="4" fill="{C}" stroke="none"/><circle cx="69" cy="59" r="4" fill="{C}" stroke="none"/>'''
C=COL['MDL'];st=[(20,70),(34,70),(34,50),(48,50),(48,30),(62,30),(62,56),(76,56),(76,80),(90,80),(90,44),(108,44)]
B['MDL']=wave_pts(st,3)+f'<path d="M20 88 H108" stroke-opacity=".3" stroke-width="2"/>'
C=COL['DMF'];B['DMF']=f'''<circle cx="64" cy="54" r="34" {fillc(C,.10)}/><circle cx="64" cy="54" r="22" stroke-width="2" stroke-opacity=".5"/><circle cx="64" cy="54" r="12" stroke-width="2" stroke-opacity=".5"/><circle cx="64" cy="54" r="5" fill="{C}" stroke="none"/><path d="M44 30 a30 30 0 0 1 22 -6" stroke-width="2.6"/>'''
C=COL['TFMX'];B['TFMX']=f'''<path d="M32 28 V86 M64 28 V86 M96 28 V86" stroke-opacity=".5" stroke-width="2.6"/><rect x="24" y="40" width="16" height="12" rx="3" fill="{C}" fill-opacity=".4"/><rect x="56" y="60" width="16" height="12" rx="3" fill="{C}" fill-opacity=".4"/><rect x="88" y="34" width="16" height="12" rx="3" fill="{C}" fill-opacity=".4"/>'''
C=COL['AMF'];B['AMF']=f'''<rect x="22" y="30" width="84" height="56" rx="6" {fillc(C,.10)}/><rect x="34" y="40" width="60" height="18" rx="4" stroke-width="2.2"/><circle cx="48" cy="49" r="5" stroke-width="2.4"/><circle cx="80" cy="49" r="5" stroke-width="2.4"/><path d="M42 86 L48 70 H80 L86 86" stroke-width="2.4"/>'''
C=COL['SFX'];sb=''.join(f'<path d="M64 {52-8*math.sin(0)} L{64+r*math.cos(math.radians(a)):.1f} {52+r*math.sin(math.radians(a)):.1f}" stroke-width="3"/>' for a,r in [(a,(34 if i%2==0 else 22)) for i,a in enumerate(range(0,360,30))])
B['SFX']=sb+f'<circle cx="64" cy="52" r="9" fill="{C}" fill-opacity=".4"/>'
C=COL['AHX'];B['AHX']=f'''<path d="M18 74 L38 34 V74 L58 34 V74 L78 34 V74 L98 34 V74" stroke-width="3"/><path d="M18 88 H34 V80 H50 V88 H66 V80 H82 V88 H100" stroke-width="2.4" stroke-opacity=".6"/>'''
C=COL['DBM'];B['DBM']=f'''<path d="M64 18 C80 30 82 52 74 70 H54 C46 52 48 30 64 18 Z" {fillc(C,.18)}/><circle cx="64" cy="46" r="7" stroke-width="2.6"/><path d="M54 62 L42 76 L54 72 M74 62 L86 76 L74 72" stroke-width="2.6"/><path d="M58 78 C58 88 64 92 64 92 C64 92 70 88 70 78" stroke-width="2.6"/>'''
C=COL['DSM'];B['DSM']=f'''<rect x="50" y="20" width="28" height="42" rx="14" {fillc(C,.22)}/><path d="M38 52 a26 26 0 0 0 52 0 M64 78 V90 M50 90 H78" stroke-width="3"/><path d="M50 34 H78 M50 42 H78" stroke-width="2" stroke-opacity=".5"/>'''
C=COL['DTM'];pads=''.join(f'<rect x="{26+i*26}" y="{26+j*22}" width="22" height="18" rx="4" fill="{C}" fill-opacity="{.45 if (i+j)%2==0 else .14}" stroke-width="2"/>' for i in range(3) for j in range(3))
B['DTM']=pads
C=COL['AMD'];B['AMD']=f'''<path d="{sine(24,104,56,17,1.5,fm=1.1,n=96)}" stroke-width="3"/><path d="M24 86 H104 M24 26 H104" stroke-opacity=".3" stroke-width="2"/>'''
C=COL['MAD'];B['MAD']=chip(C,30,32,68,42,6)+f'<path d="M44 53 H56 L62 40 L70 66 L76 53 H86" stroke-width="2.6"/>'
C=COL['A2M'];B['A2M']=f'''<circle cx="48" cy="54" r="20" stroke-width="3" {fillc(C,.12)}/><circle cx="80" cy="54" r="20" stroke-width="3" {fillc(C,.12)}/><path d="M48 54 H80" stroke-width="3" stroke-dasharray="2 6"/><path d="M92 32 L104 24 M96 54 H108" stroke-width="0"/>{dot(48,54,4,C)}{dot(80,54,4,C)}'''
C=COL['HERAD'];B['HERAD']=f'''<path d="M32 26 H96 V58 C96 76 80 86 64 92 C48 86 32 76 32 58 Z" {fillc(C,.14)}/><path d="M44 58 C50 44 56 44 62 58 S74 72 80 58 S86 56 88 58" stroke-width="2.6"/><path d="M64 30 V42" stroke-width="2.6"/>'''
C=COL['RAD'];B['RAD']=f'''<path d="M64 88 V46 M50 88 L64 46 L78 88" stroke-width="3"/>{dot(64,40,4.5,C)}<path d="M48 34 a22 22 0 0 1 0 -0.1 M46 44 a24 24 0 0 1 4 -24 M82 44 a24 24 0 0 0 -4 -24 M36 50 a34 34 0 0 1 6 -36 M92 50 a34 34 0 0 0 -6 -36" stroke-width="2.6"/>'''
C=COL['LDS'];B['LDS']=f'''<rect x="34" y="20" width="60" height="74" rx="8" {fillc(C,.10)}/><circle cx="64" cy="38" r="7" stroke-width="2.6"/><circle cx="64" cy="68" r="17" {fillc(C,.2)}/><circle cx="64" cy="68" r="7" fill="{C}" stroke="none"/>'''
C=COL['UMX'];hexp=[(64+34*math.cos(math.radians(a+30)),50+34*math.sin(math.radians(a+30))) for a in range(0,360,60)]
B['UMX']=f'<path d="M'+' L'.join(f'{x:.1f} {y:.1f}' for x,y in hexp)+f' Z" {fillc(C,.12)}/><path d="M48 36 V54 a16 16 0 0 0 32 0 V36" stroke-width="3.4"/>'
C=COL['GDM'];B['GDM']=f'''<path d="M64 22 C42 22 42 44 40 60 L34 74 H94 L88 60 C86 44 86 22 64 22 Z" {fillc(C,.14)}/><path d="M56 82 a8 8 0 0 0 16 0" stroke-width="3"/><path d="M64 14 V22" stroke-width="3"/>'''
C=COL['ML'];B['ML']=f'''<path d="M20 36 H108 M20 48 H108 M20 60 H108 M20 72 H108 M20 84 H108" stroke-width="2" stroke-opacity=".45"/><ellipse cx="50" cy="66" rx="9" ry="6.5" transform="rotate(-20 50 66)" fill="{C}" stroke="none"/><path d="M58 63 V30 L84 38" stroke-width="3"/><ellipse cx="78" cy="54" rx="9" ry="6.5" transform="rotate(-20 78 54)" fill="{C}" stroke="none"/><path d="M86 51 V38" stroke-width="3"/>'''
oc=[(64+32*math.cos(math.radians(a+22.5)),52+32*math.sin(math.radians(a+22.5))) for a in range(0,360,45)]
C=COL['OKT'];B['OKT']='<path d="M'+' L'.join(f'{x:.1f} {y:.1f}' for x,y in oc)+f' Z" {fillc(C,.10)}/>'+''.join(dot(f'{64+20*math.cos(math.radians(a)):.1f}',f'{52+20*math.sin(math.radians(a)):.1f}',3.4,C) for a in range(0,360,45))+dot(64,52,5,C)
C=COL['P61'];B['P61']=f'''<circle cx="64" cy="54" r="32" {fillc(C,.10)}/><path d="M54 36 L88 54 L54 72 Z" fill="{C}" fill-opacity=".4" stroke-width="3"/>'''
C=COL['AON'];import random;random.seed(7);nz=[(20+i*4,54+random.randint(-26,26)*(1-abs(i-11)/14)) for i in range(23)]
B['AON']=wave_pts([(a,round(b,1)) for a,b in nz],2.6)+f'<path d="M20 88 H108" stroke-opacity=".3" stroke-width="2"/>'
C=COL['SA'];B['SA']=f'''<circle cx="64" cy="52" r="8" fill="{C}" fill-opacity=".4"/><circle cx="64" cy="52" r="18" stroke-width="2.6" stroke-opacity=".85"/><circle cx="64" cy="52" r="28" stroke-width="2.6" stroke-opacity=".55"/><circle cx="64" cy="52" r="38" stroke-width="2.6" stroke-opacity=".3"/>'''
C=COL['FC'];B['FC']=f'''<ellipse cx="64" cy="52" rx="36" ry="13" transform="rotate(30 64 52)" stroke-width="2.6"/><ellipse cx="64" cy="52" rx="36" ry="13" transform="rotate(-30 64 52)" stroke-width="2.6"/><ellipse cx="64" cy="52" rx="36" ry="13" stroke-width="2.6"/>{dot(64,52,6,C)}'''
C=COL['BP'];B['BP']=f'''<rect x="22" y="22" width="84" height="60" rx="8" {fillc(C,.10)}/><path d="{sine(30,98,52,16,2.5)}" stroke-width="2.8"/><path d="M52 90 H76 M64 82 V90" stroke-width="3"/><path d="M30 52 H98 M64 28 V76" stroke-width="1.6" stroke-opacity=".3"/>'''
C=COL['SD1'];B['SD1']=chip(C,26,30,76,46,8)+f'<path d="M38 64 L52 40 V64 L66 40 V64 L80 40 V64" stroke-width="2.6"/>'
C=COL['SD2'];B['SD2']=chip(C,26,30,76,46,8)+f'<path d="M38 52 H46 V40 H60 V64 H74 V40 H88 V52" stroke-width="2.6"/>'
import sys
for n,b in B.items():
    open(__import__('os').path.join(__import__('os').path.dirname(__file__),f'{n}.svg'),'w').write(tile(n,COL[n],b))
print(len(B),sorted(set(COL)-set(B)))
