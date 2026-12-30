import sys
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
def make(src,dst,name,track,**axes):
    f=TTFont(src)
    if 'fvar' in f:
        have={a.axisTag:(a.minValue,a.defaultValue,a.maxValue) for a in f['fvar'].axes}
        loc={k:axes.get(k,v[1]) for k,v in have.items()}
        f=instancer.instantiateVariableFont(f,loc)
    upm=f['head'].unitsPerEm; d=round(track*upm)
    h=f['hmtx']
    for g,(a,l) in list(h.metrics.items()):
        if a>0: h.metrics[g]=(max(a+d,0),l+d//2)
    # outlines move with the side bearing
    if 'glyf' in f:
        gl=f['glyf']
        for g in gl.keys():
            x=gl[g]
            if x.numberOfContours>0:
                x.coordinates.translate((d//2,0)); x.recalcBounds(gl)
    for t in ('HVAR','STAT','MVAR','avar'):
        if t in f: del f[t]
    for r in list(f['name'].names):
        if r.nameID in (1,3,4,6,16,17,21,22,25): f['name'].removeNames(nameID=r.nameID)
    for i,s in ((1,name),(2,'Regular'),(3,name),(4,name),(6,name.replace(' ',''))): f['name'].setName(s,i,3,1,0x409)
    # Every character stays, but not the other shapes that a program has to ask for: of those we only want digits of one width.
    o=subset.Options(); o.layout_features=['ccmp','locl','mark','mkmk','kern','liga','clig','calt','rlig','frac','numr','dnom','tnum']
    o.name_IDs=o.name_languages=['*']; o.glyph_names=False; o.notdef_outline=True; o.drop_tables+=['meta']
    s=subset.Subsetter(o); s.populate(unicodes=f.getBestCmap()); s.subset(f)
    f.save(dst); print(dst)
import os
os.makedirs('fonts2',exist_ok=True)
for n,src,ax in (('Geist','ttf/Geist.ttf',{}),('InterTight','ttf/InterTight.ttf',{}),('InstrumentSans','ttf/InstrumentSans.ttf',{}),('Bricolage','ttf/Bricolage.ttf',{'opsz':48}),('Hanken','ttf/Hanken.ttf',{}),('Schibsted','ttf/Schibsted.ttf',{})):
    make(src,f'fonts2/{n}-title.ttf',f'B {n} T',-0.03,wght=650,**ax)
make('ttf/InstrumentSerif.ttf','fonts2/InstrumentSerif-title.ttf','B ISerif T',-0.015)
out=os.path.dirname(os.path.abspath(__file__))+'/'
os.makedirs(out,exist_ok=True)
make('ttf/Geist.ttf',out+'geist-title.ttf','Bloodify Geist Title',-0.042,wght=620)
for n,w in (('regular',400),('medium',500),('half',590),('bold',650)): make('ttf/Geist.ttf',out+f'geist-{n}.ttf',f'Bloodify Geist {n}',-0.008,wght=w)
make('ttf/InstrumentSerif.ttf',out+'serif-title.ttf','Bloodify Instrument Serif Title',-0.018)
