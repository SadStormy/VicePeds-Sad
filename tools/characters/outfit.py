"""Turns Lance's outfit file (as XML) into the new character's:
    python -I outfit.py IN.xml OUT.xml NEWNAME [PIECE COLOUR NORMAL [SHINE]] [--fp-head FPHEAD] [--fp-layer eyewear|hat|hair]
PIECE and the images (16 hex digits each, or names) replace the importer's own; optional SHINE replaces _0x9D1000D8
(material roughness/metallic/specular atlas). His teeth and eyecaps draw nothing.
His trousers become the carrier that holds the custom model (or body-only mesh when --fp-head is provided).
When --fp-head is given, Lance's CBEF8B73 slot carries the custom FP-head piece on a native GTA VI First-Person
head-culled layer (eyewear 0x9C572C78, hat 0xF0ACEDC1, or hair 0xC31870ED) sharing the same colour/normal/shine atlas
so the head/hair/tagged parts hide from the First-Person camera while STILL rendering in shadows and mirror reflections.
Every kit and outfit gets an id of its own: 26 of Lance's 41 kits are also in the shared list, where ours must not be looked up."""
import os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
def joaat(s):
    h=0
    for c in s.lower().encode(): h=(h+c)&0xffffffff; h=(h+(h<<10))&0xffffffff; h^=h>>6
    h=(h+(h<<3))&0xffffffff; h^=h>>11; return (h+(h<<15))&0xffffffff
CARRIER=("c275eb5c3c7db5a6","6bc24b5b3e710d12","d3ccc5feb0ff12f9","fe35e88af2135e53"); WEAR="62082400c5b76fb4"
NOTHING=("962a8a33a272f9f1","f4eea77eca361cd0","f4eea77eca361cd0","5505d5dbbfdafe50")      # clothes: kit 9896B788's
HAIRLESS=("a2a07dbbc5a1491a","f339d8238a57291e","05a0499ff2e80b70","beeec5895133af62")     # hair: what his own hair draws under a mask
FIELDS=("_0x41ACF8EB","_0xEAD733FC","_0xD689B17F","_0x9D1000D8")
PANTS,PANTS_BASE,PANTS_ITEM="72D00C4B","6A563352","D81F3162"
FP_HEAD_SLOT="CBEF8B73"
CLOTHES=("CBEF8B73","38E90941","D9791A62","403124FB","DF3C7B22","C3774A65"); HAIR=("53C35519","E9981963","A6B92CF0")
BARE=('66a0967033c2d971','c4ad4f71d527d1fe')      # the pieces teethmodular_mr1_000 (they showed at the chin) and eyecapsgeneric_mr1_000, in whatever kit has them
LAYERS=("0xB4D9D470","0xE0622B84","0xC31870ED","0xD23C8F39","0xFE838E0E"); TAGS=("0x6E40CCF6","0x612D31EA","0x90E97AD8")
FP_LAYER_HASH={"eyewear":"0x9C572C78","hat":"0xF0ACEDC1","hair":"0xC31870ED"}
KIT='        <Item type="_0xF795E8BA">'; OUTFIT='        <Item type="_0xA9D57751">'
def images(rec,v):
    for f,x in zip(FIELDS,v): rec=re.sub(rf'(<{f} hex="1">)(?!0{{16}})[0-9a-f]{{16}}<',rf'\g<1>{x}<',rec)
    return rec
def hide(m):
    n=int(m[1]); body=m[2]; ls=iter(sorted(LAYERS[:n],key=lambda x:int(x,16)))
    body=re.sub(r'(<_0x6098A50E>)0x[0-9A-F]{8}',lambda k:k[1]+next(ls),body); return f'<_0x35FF19D7 n="{n}">'+re.sub(r'>[0-9a-f]{64}<','>'+'f'*64+'<',body)+'</_0x35FF19D7>'
def tags(m):
    it=iter(TAGS); return m[1]+re.sub(r'0x[0-9A-F]{8}(?=</Item>)',lambda k:next(it,k[0]),m[2])
def _hx(v):
    from hashes import name64
    return (int(v,16) if re.fullmatch('[0-9a-f]{16}',v) else name64(v)).to_bytes(8,'little').hex()
def main(src,dst,new,*own,fp_head=None,fp_layer="eyewear"):
    pos=[]
    it=iter(own)
    for tok in it:
        if tok=="--fp-head": fp_head=next(it)
        elif tok=="--fp-layer": fp_layer=next(it)
        else: pos.append(tok)
    carrier=CARRIER
    if pos:
        mapped=tuple(map(_hx,pos))
        carrier=mapped[:4] if len(mapped)>=4 else (*mapped,CARRIER[3])
    fp_carrier=(_hx(fp_head),carrier[1],carrier[2],carrier[3]) if fp_head else None
    fp_layer_hex=FP_LAYER_HASH.get(str(fp_layer or "eyewear").lower(),FP_LAYER_HASH["eyewear"])
    s=open(src,encoding='utf-8').read(); ids=[]
    def rec(m):
        r=m[0]; i=re.search(r'<_0x65121749>0x([0-9A-F]{8})<',r)[1]; ids.append(i)
        if OUTFIT in r: return r
        if i in (PANTS,PANTS_BASE): r=images(r,carrier)
        if i==PANTS:
            assert r.count('0x1A271DE4')==2==r.count('0x1D543995'); r=r.replace('0x1A271DE4','0x1D543995')  # both image slots the same: items cannot be removed
            r=re.sub(r'(<_0x7DEBA6F8 hex="1">)[0-9a-f]{16}',rf'\g<1>{WEAR}',r)
        if i==PANTS_BASE:
            r,n=re.subn(r'<_0x35FF19D7 n="(\d)">(.*?)</_0x35FF19D7>',hide,r,flags=re.S); assert n==3
            r,n=re.subn(r'(<_0x83698D93 n="\d">)(.*?)(?=</_0x83698D93>)',tags,r,flags=re.S); assert n==3
            r=re.sub(r'(<_0x1D52BC91>)0x[0-9A-F]{8}',r'\g<1>0x64B4D967',r)
        if i==PANTS_ITEM: r,n=re.subn(r'(<_0xE13EBAF8>)0x[0-9A-F]{8}',r'\g<1>0x00000000',r); assert n==1
        if fp_carrier and i==FP_HEAD_SLOT:
            r=images(r,fp_carrier)
            r=re.sub(r'(<_0x1D52BC91>)0x[0-9A-F]{8}',rf'\g<1>{fp_layer_hex}',r)
        elif i in CLOTHES or any(b in r for b in BARE): r=images(r,NOTHING)
        if i in HAIR: r=images(r,HAIRLESS)
        return r
    s=re.sub(rf'^(?:{re.escape(KIT)}|{re.escape(OUTFIT)})$.*?^        </Item>$',rec,s,flags=re.S|re.M); assert len(ids)==46==len(set(ids)),len(ids)
    assert not any(b in s for b in BARE) and s.count(carrier[0])==5
    if fp_carrier: assert s.count(fp_carrier[0])>=1
    own_map={i:'%08X'%joaat(f'{new}_{i}') for i in ids}; assert len(set(own_map.values())|set(ids))==92
    s,n=re.subn(r'(<_0x(?:65121749|080EEC39)>0x)([0-9A-F]{8})<',lambda m:m[1]+own_map.get(m[2],m[2])+'<',s)
    open(dst,'w',encoding='utf-8',newline='\n').write(s); print('outfit 56E21FF9 is now',own_map['56E21FF9'],'; id fields',n)
if __name__=='__main__': main(*sys.argv[1:])
