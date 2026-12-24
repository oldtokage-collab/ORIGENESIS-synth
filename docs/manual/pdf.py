"""Makes the PDF of a manual from its Markdown.

    python docs/manual/pdf.py QuickStart_ja Reference_ja

    python docs/manual/pdf.py --covers     only pictures of the covers: both designs, every language

The end of a book's name (_ja, _en, _zh-Hans, _zh-Hant) picks the font. The version,
the titles, the cover's design (black, white) and the words of the last page are in
cover/book.json. The PDFs go to build/pdf/, which is not in Git. Needs Playwright (tools/.venv-playwright) and
Microsoft Edge. It prints broken pictures, dead links, links to files (there must be
none: they would hold a path) and fonts other than the book's own.
"""
import html,json,re,sys,pathlib
from playwright.sync_api import sync_playwright
sys.stdout.reconfigure(encoding="utf-8")
D=pathlib.Path(__file__).resolve().parent; R=D.parent.parent; F=R/"assets"/"fonts"; O=R/"build"/"pdf"
if len(sys.argv)<2: sys.exit(__doc__)
O.mkdir(parents=True,exist_ok=True)
BOOK=json.loads((D/"cover"/"book.json").read_text(encoding="utf-8"))
def slug(h): return re.sub(r"[^\w\- ]","",re.sub(r"[`*]","",h.strip().lower())).replace(" ","-")
def inline(s):
    keep=[]
    def hold(x): keep.append(x); return f"\0{len(keep)-1}\0"
    s=re.sub(r"`([^`]+)`",lambda m:hold(f"<code{' class=cmd' if len(m[1])>50 else str()}>{html.escape(m[1])}</code>"),s)
    s=html.escape(s,quote=False)
    s=re.sub(r"!\[([^\]]*)\]\(([^)]+)\)",lambda m:hold(f'<img alt="{m[1]}" class="{pathlib.Path(m[2]).stem}" src="{(D/m[2]).as_uri()}">'),s)
    # links inside the book stay; links to other files become plain text (a file link would hold a path)
    s=re.sub(r"\[([^\]]+)\]\(([^)]+)\)",lambda m:f'<a href="{m[2]}">{m[1]}</a>' if m[2].startswith("#") else f"<b>{m[1]}</b>",s)
    s=re.sub(r"\*\*(.+?)\*\*",r"<b>\1</b>",s)
    while "\0" in s: s=re.sub("\0(\\d+)\0",lambda m:keep[int(m[1])],s)
    return s
NW=lambda c:" class=nw" if len(re.sub(r"[`*]|\]\([^)]*\)|<!--.*?-->","",c))<=13 else ""
def conv(t):
    t=re.sub(r"<!--.*?-->","",t,flags=re.S); L=t.split("\n"); o=[]; i=0
    li=r"^(\s*)(\d+\.|-)\s+(.*)$"
    while i<len(L):
        l=L[i]
        if not l.strip(): i+=1; continue
        if m:=re.match(r"^(#+) (.+)$",l):
            n=len(m[1]); o.append(f'<h{n} id="{slug(m[2])}">{inline(m[2])}</h{n}>'); i+=1
        elif l.strip()=="---": i+=1
        elif l.startswith("|"):
            r=[]
            while i<len(L) and L[i].startswith("|"): r.append([c.strip() for c in L[i].strip().strip("|").split("|")]); i+=1
            pic=' class="pics"' if "![" in "".join(r[2] if len(r)>2 else []) else ""
            o.append(f"<table{pic}><thead><tr>"+"".join(f"<th>{inline(c)}</th>" for c in r[0])+"</tr></thead>"+"".join("<tr>"+"".join(f"<td{NW(c) if j==0 or j==len(x)-1 else str()}>{inline(c)}</td>" for j,c in enumerate(x))+"</tr>" for x in r[2:])+"</table>")
        elif l.startswith(">"):
            q=[]
            while i<len(L) and L[i].startswith(">"): q.append(L[i][1:].strip()); i+=1
            o.append("<blockquote>"+"".join(f"<p>{inline(p)}</p>" for p in "\n".join(q).split("\n\n"))+"</blockquote>")
        elif re.match(li,l):
            def lst(ind):
                nonlocal i
                tag=None; h=""
                while i<len(L) and (m:=re.match(li,L[i])) and len(m[1])>=ind:
                    if len(m[1])>ind: h=h[:-5]+lst(len(m[1]))+"</li>"; continue
                    k="ul" if m[2]=="-" else "ol"
                    if tag and k!=tag: h+=f"</{tag}>"; tag=None
                    if not tag: h+=f"<{k}"+(f' start="{m[2][:-1]}"' if k=="ol" else "")+">"; tag=k
                    h+=f"<li>{inline(m[3])}</li>"; i+=1
                return h+f"</{tag}>"
            o.append(lst(len(re.match(li,l)[1])))
        else:
            p=[]
            while i<len(L) and L[i].strip() and not re.match(r"^(#|\||>|---)",L[i]) and not re.match(li,L[i]): p.append(L[i]); i+=1
            c=' class="fig"' if p[0].startswith("![") else ' class="lab"' if re.match(r"^\*\*[^*]+\*\*$"," ".join(p)) else ""  # lab: a small heading
            o.append(f"<p{c}>{inline(' '.join(p))}</p>")
    return "\n".join(o)
u=lambda n:(F/n).as_uri()
CJK={"zh-Hans":"SC","zh-Hant":"TC"}
def css(lang): return f"""@font-face{{font-family:J;src:url({u(f'NotoSans{CJK.get(lang,"JP")}-Regular.otf')})}}
{"@font-face{font-family:J;src:url("+u('NotoSansSC-Regular.otf')+");unicode-range:U+7B80,U+8BED}" if lang=="ja" else ""}
@font-face{{font-family:M;src:url({u('JetBrainsMono-Regular.ttf')})}}
body{{font:10.3pt/1.75 J,sans-serif;color:#1b1c22;margin:0}}
h1{{font-size:23pt;margin:0 0 6mm;border-bottom:2pt solid #ff4d5e;padding-bottom:3mm}}
h2{{font-size:16pt;margin:9mm 0 3mm;border-left:4pt solid #ff4d5e;padding-left:3mm;break-after:avoid}}
h3{{font-size:12.5pt;margin:6mm 0 2mm;break-after:avoid}} h4{{font-size:11pt;margin:4mm 0 1.5mm;break-after:avoid}}
p{{margin:2mm 0}} .lab{{break-after:avoid}} li{{margin:.8mm 0}} a{{color:#c22638;text-decoration:none}}
code{{font-family:M,J;font-variant-ligatures:none;font-size:.92em;background:#eceef3;border:.5pt solid #cfd2dc;border-radius:3pt;padding:0 3pt;white-space:nowrap}}
code.cmd{{white-space:normal;overflow-wrap:anywhere}}
table{{border-collapse:collapse;width:100%;margin:3mm 0;font-size:9.6pt;line-height:1.6}}
th,td{{border:.5pt solid #c6c9d3;padding:1.3mm 2.2mm;text-align:left;vertical-align:top}} th{{background:#f1f2f6}} th,.nw{{white-space:nowrap}} tr{{break-inside:avoid}}
blockquote{{margin:3mm 0;padding:1.5mm 4mm;background:#fff3f4;border-left:3pt solid #ff9aa5;break-inside:avoid}}
.fig{{text-align:center;break-inside:avoid;margin:3mm 0}} .fig img{{width:102mm;max-width:100%}}
.fig img.play_map,.fig img.keys{{width:145mm}} .fig img.web_pc,.fig img.web_top,.fig img.web_slots,.fig img.web_split{{width:165mm}} .fig img.web_channel,.fig img.web_env,.fig img.web_paint,.fig img.web_files,.fig img.web_patches,.fig img.web_waves{{width:150mm}} .fig img.web_phone{{width:62mm}} .fig img.web_login{{width:105mm}}
.pics img{{width:100%;display:block}} ol,ul{{margin:2mm 0;padding-left:7mm}}"""
# The cover, a whole page. The logo keeps its shape and colours: its own black is the page's
# black, or on white paper a black band behind it.
LOGO=re.sub(r"<(metadata|!--).*?(</metadata>|-->)|<rect[^>]*/>","",(D/"cover"/"logo.svg").read_text(encoding="utf-8"),flags=re.S)
LOGO=re.sub(r"<svg [^>]*>",'<svg class="logo" viewBox="0 -18 451 84">',LOGO)
def cover_css(lang,book): return f"""@font-face{{font-family:G;src:url({u('SpaceGrotesk-Medium.ttf')})}}
@page{{size:A4;margin:16mm 17mm 17mm;@bottom-left{{content:"ORIGENESIS {BOOK['books'][book]['title'][lang]}";font:7.5pt J;color:#777}}@bottom-right{{content:counter(page);font:7.5pt J;color:#777}}}}
@page cover{{margin:0;@bottom-left{{content:none}}@bottom-right{{content:none}}}}
.cover{{page:cover;position:relative;width:210mm;height:297mm;overflow:hidden;background:#fff;color:#1b1c22}}
.cover>*{{position:absolute;margin:0;line-height:1.3}} .cover .band{{left:0;top:43.5mm;width:100%;height:41.5mm;background:#0E1117}}
.cover.black{{background:#0E1117;color:#F2F2F2}} .cover.black .band{{top:0;height:100%}}
.cover .side{{left:0;top:0;width:9mm;height:100%;background:{BOOK['books'][book]['accent']}}}
.cover .logo{{left:30mm;top:52mm;width:132mm;overflow:visible}}
.cover .title{{left:30mm;top:142mm;font-size:32pt;letter-spacing:.02em}}
.cover .lang{{left:30mm;top:162mm;font-size:13pt}} .cover .version{{left:30mm;top:258mm;font:12pt G,J}} .cover .copy{{left:30mm;top:266mm;font:9.5pt G,J}}
.cover .lang,.cover .copy{{color:#5d606c}} .cover.black .lang,.cover.black .copy{{color:#a4a8b6}}
.last{{font-size:8pt;line-height:1.7;color:#666;border-top:.5pt solid #c6c9d3;padding-top:2.5mm;margin-top:10mm;break-inside:avoid}} .last p{{margin:0}}"""
def cover(lang,book,design): return (f'<section class="cover {design}"><div class="band"></div><div class="side"></div>{LOGO}'
    f'<p class="title">{BOOK["books"][book]["title"][lang]}</p><p class="lang">{BOOK["languages"][lang]}</p>'
    f'<p class="version">Version {BOOK["version"]}</p><p class="copy">{BOOK["copyright"]}</p></section>')
def last(lang):
    if not BOOK["last_page"][lang]: sys.exit(f"cover/book.json: no last_page words for {lang} yet")
    return '<div class="last">'+"".join(f"<p>{x}</p>" for x in BOOK["last_page"][lang]+[BOOK["copyright"]])+"</div>"
def doc(lang,book,body): return (f'<!DOCTYPE html><html lang="{lang}"><meta charset="utf-8"><title>ORIGENESIS {BOOK["books"][book]["title"][lang]}</title>'
    f"<style>{css(lang)}{cover_css(lang,book)}</style>{body}</html>")
FIT=r"""()=>{const H=264/25.4*96-2, swaps=new Map(); let shr=0, sw=0;
const step=()=>{const A=[];
 for(const e of document.body.children){const T=e.tagName;
  if(T=='SCRIPT'||T=='STYLE'||e.matches('.cover,.last'))continue;
  if(T=='TABLE'){const hd=e.tHead.offsetHeight;[...e.rows].forEach((r,i)=>A.push({e,r,b:r.getBoundingClientRect(),keep:i==0,hd:i>1?hd:0}))}
  else if(T=='UL'||T=='OL')[...e.children].forEach(r=>A.push({e,b:r.getBoundingClientRect()}));
  else A.push({e,b:e.getBoundingClientRect(),keep:/^H[1-4]$/.test(T)||e.classList.contains('lab'),fig:e.classList.contains('fig')})}
 let start=A[0].b.top, i=0; const gaps=[];
 while(i<A.length){let j=i; while(A[j].keep&&j+1<A.length)j++;
  const g=A[j]; const top=A[i].b.top;
  if(g.b.bottom-start>H){const gap=H-(top-start);
   if(g.fig){const im=g.e.querySelector('img'),h=im.offsetHeight,over=g.b.bottom-start-H+3,full=+(im.dataset.h||h);im.dataset.h=full;
    if(h-over>=full*0.62){im.style.width=(im.offsetWidth*(h-over)/h)+'px';shr++;return true}
    const nx=g.e.nextElementSibling,k=swaps.get(g.e)||0;
    if(gap>70&&k<2&&nx&&/^(P|UL|OL|BLOCKQUOTE|TABLE)$/.test(nx.tagName)&&!nx.matches('.fig,.lab')&&!g.e.previousElementSibling.matches('.lab')){im.style.width='';g.e.before(nx);swaps.set(g.e,k+1);sw++;return true}}
   if(gap>150)gaps.push(Math.round(gap/H*100)+'% before '+(A[i].e.textContent.trim().slice(0,18)||g.e.innerHTML.slice(0,30)));
   start=top-(A[i].hd||0)}
  i=j+1}
 const l=document.querySelector('.last'), room=H-(A[A.length-1].b.bottom-start)-l.offsetHeight-26;
 if(room>38)l.style.marginTop=room+'px';  // down to the foot of the last page
 return gaps};
let g,n=0; while((g=step())===true&&n++<400); return 'shrunk '+shr+' moved '+sw+' gaps '+JSON.stringify(g)}"""
with sync_playwright() as p:
    b=p.chromium.launch(channel="msedge")
    if sys.argv[1]=="--covers":
        (O/"covers").mkdir(exist_ok=True)
        g=b.new_page(viewport=dict(width=820,height=1130),device_scale_factor=1.5)
        for design in ("black","white"):
            for lang in BOOK["languages"]:
                for book in BOOK["books"]:
                    f=O/"covers"/f"{design}_{book}_{lang}.html"; f.write_text(doc(lang,book,cover(lang,book,design)),encoding="utf-8")
                    g.goto(f.as_uri()); g.evaluate("document.fonts.ready"); g.locator(".cover").screenshot(path=str(f.with_suffix(".png")))
        print("covers in",(O/"covers").relative_to(R)); b.close(); sys.exit()
    for n in sys.argv[1:]:
        book,lang=n.rsplit("_",1); t=(D/f"{n}.md").read_text(encoding="utf-8")
        out=O/f"ORIGENESIS_{BOOK['books'][book]['file']}_{lang}_v{BOOK['version']}.pdf"
        f=O/f"{n}.html"; f.write_text(doc(lang,book,cover(lang,book,BOOK["design"])+conv(t)+last(lang)),encoding="utf-8")
        g=b.new_page(viewport=dict(width=665,height=998)); g.emulate_media(media="print"); g.goto(f.as_uri()); g.evaluate("document.fonts.ready")
        print(n,"layout",g.evaluate(FIT))
        broken=g.evaluate("[...document.images].filter(i=>!i.naturalWidth).length+' broken images, '+document.images.length+' images, '+[...document.querySelectorAll('a')].filter(a=>!document.getElementById(decodeURIComponent(a.hash.slice(1)))).length+' dead links'")
        g.pdf(path=str(out),prefer_css_page_size=True,print_background=True)
        d=out.read_bytes()
        odd=sorted({x.decode() for x in re.findall(rb"/FontName */[A-Z]+\+([\w-]+)",d)}-{"JetBrainsMono-Regular","SpaceGrotesk-Medium",f"NotoSans{CJK.get(lang,'JP')}-Regular"}); print(n,"other fonts:",odd)
        print(out.name,broken,len(d)//1024,"KB, pages",len(re.findall(rb"/Type\s*/Page\b",d)),"file links:",d.count(b"file:"))
    b.close()
