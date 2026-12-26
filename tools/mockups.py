from PIL import Image, ImageDraw, ImageFont
import os
W,H=480,800; M=24
ROOT=os.path.join(os.path.dirname(os.path.abspath(__file__)),".."); F=ROOT+"/assets/fonts/AtkinsonHyperlegibleNext.ttf"; OUT=ROOT+"/docs/mockups"
os.makedirs(OUT,exist_ok=True)
_c={}
def font(s,w=400):
    if (s,w) not in _c:
        f=ImageFont.truetype(F,s); f.set_variation_by_axes([w]); _c[s,w]=f
    return _c[s,w]
class S:
    def __init__(s):
        s.im=Image.new("1",(W,H),1); s.d=ImageDraw.Draw(s.im); s.d.fontmode="1"
    def t(s,x,y,txt,size=30,w=400,fill=0,a="lm"):   # y = vertical middle
        f=font(size,w); s.d.text((x,y),txt,font=f,fill=fill,anchor=a)
        L=s.d.textlength(txt,font=f)
        lo=x if a[0]=="l" else x-L if a[0]=="r" else x-L/2
        assert lo>=0 and lo+L<=W, ("overflow",txt,lo+L)
        return L
    def wrap(s,txt,size,width,w=400):
        out=[];cur=""
        for q in txt.split():
            n=(cur+" "+q).strip()
            if s.d.textlength(n,font=font(size,w))<=width: cur=n
            else: out.append(cur);cur=q
        return out+[cur]
    def line(s,y,w=1,x0=M,x1=W-M): s.d.line((x0,y,x1,y),fill=0,width=w)
    def battery(s,x,y,p):
        s.d.rectangle((x,y-8,x+30,y+8),outline=0,width=2); s.d.rectangle((x+32,y-4,x+34,y+4),fill=0)
        s.d.rectangle((x+4,y-4,x+4+int(22*p/100),y+4),fill=0)
    def wifi(s,cx,y):
        for r in (18,11): s.d.arc((cx-r,y+8-r,cx+r,y+8+r),225,315,fill=0,width=3)
        s.d.ellipse((cx-3,y+3,cx+3,y+9),fill=0)
    def status(s,pend=0,synced="Synced 2:10",net=True):
        y=24; s.t(M,y,"2:14 PM",24,700)
        s.t(W-M,y,"82%",24,a="rm"); s.battery(W-M-94,y,82); s.wifi(W-M-122,y)
        if not net: s.d.line((W-M-138,y-12,W-M-106,y+12),fill=1,width=9); s.d.line((W-M-138,y-12,W-M-106,y+12),fill=0,width=3)
        txt=f"{pend} waiting" if pend else synced
        s.t(W-M-150,y,txt,24,a="rm"); s.line(47,2,0,W)
    def title(s,txt,right=None):
        s.t(M,86,txt,42,700)
        if right: s.t(W-M,90,right,24,a="rm")
    def hints(s,*h):
        s.line(H-48,2,0,W); h=[q for q in h if q]
        ws=[s.d.textlength(q,font=font(22)) for q in h]; g=(W-2*M-sum(ws))/max(1,len(h)-1); x=M
        assert g>=14,(g,h)
        for q,w in zip(h,ws): s.t(x,H-23,q,22); x+=w+g-0.01
    def box(s,x,y,on=False,fill=0):
        s.d.rectangle((x,y-13,x+26,y+13),outline=fill,width=3)
        if on: s.d.line((x+6,y,x+11,y+7,x+21,y-7),fill=fill,width=4)
    def save(s,n): s.im.save(f"{OUT}/{n}.png"); return s.im
ims=[]
# 1 home
s=S(); s.status(); s.t(M,86,"Saturday, Dec 26",36,700)
s.t(M,134,"Next up",24,700)
for i,q in enumerate(["Reply to the landlord","Book dentist for January","Ask the garage about…"]):
    y=176+i*46; s.box(M,y); s.t(M+42,y,q,30)
s.line(312,2)
rows=[("Todos","6 open"),("Notes","42 notes"),("Recordings","hold BOOT to record"),("Books","Walden, 34%"),("Muse",""),("Setup","")]
for i,(a,b) in enumerate(rows):
    y=356+i*66; sel=i==0
    if sel: s.d.rectangle((12,y-31,W-12,y+31),fill=0)
    s.t(M+4,y,a,34,700,fill=int(sel)); s.t(W-M-4,y,b,24,fill=int(sel),a="rm")
s.hints("Up/Down: move","","Press: open"); ims.append(("Home",s.save("1-home")))
# 2 todos
s=S(); s.status(1); s.title("Todos","6 open")
def head(y,q): s.t(M,y,q,26,700); s.line(y+20,1)
y=140; head(y,"Home"); y+=52
def item(q,sel=False,on=False):
    global y
    ls=s.wrap(q,30,W-M-66-16); h=len(ls)*36
    if sel: s.d.rectangle((12,y-26,W-12,y+h-10),fill=0)
    s.box(M,y,on,int(sel))
    for k,l in enumerate(ls):
        n=s.t(66,y+k*36,l,30,fill=int(sel))
        if on: s.d.line((66,y+k*36,66+n,y+k*36),fill=0,width=2)
    y+=h+20
item("Reply to the landlord"); item("Book dentist for January",True); item("Buy milk",on=True)
item("Ask the garage about the noise when braking"); y+=8; head(y,"Work"); y+=52
item("Send Q1 plan to the team"); item("Review lab order"); item("Return library books")
s.hints("Up/Down: move","Press: tick","Hold: back"); ims.append(("Todos",s.save("2-todos")))
# 3 after recording
s=S(); s.status(1); s.title("Recording saved"); s.t(M,136,"0:24 long, kept on the SD card",26)
for i,(a,b) in enumerate([("Note","Transcribe to a new note in Inbox"),("Todo","Add to your todo list"),("Discard","Delete this recording")]):
    y0=190+i*124; sel=i==0
    s.d.rectangle((M,y0,W-M,y0+104),outline=0,width=3,fill=0 if sel else 1)
    s.t(M+22,y0+36,a,36,700,fill=int(sel)); s.t(M+22,y0+76,b,24,fill=int(sel))
for k,l in enumerate(s.wrap("If you don't choose, it becomes a note after 30 seconds.",26,W-2*M)): s.t(M,600+k*34,l,26)
s.hints("Up/Down: move","","Press: choose"); ims.append(("After recording",s.save("3-after-recording")))
# 4 reading
s=S(); s.t(M,28,"Walden",22); s.t(W-M,28,"Where I Lived",22,a="rm")
txt=["I went to the woods because I wished to live deliberately, to front only the essential facts of life, and see if I could not learn what it had to teach, and not, when I came to die, discover that I had not lived.",
"I did not wish to live what was not life, living is so dear; nor did I wish to practise resignation, unless it was quite necessary. I wanted to live deep and suck out all the marrow"]
y=76
for p in txt:
    for l in s.wrap(p,32,W-2*M-4): s.t(M,y,l,32); y+=44
    y+=20
assert y<H-50,y
s.d.rectangle((M,H-46,W-M,H-42),outline=0); s.d.rectangle((M,H-46,M+int((W-2*M)*.34),H-42),fill=0)
s.t(M,H-22,"Page 6 of 21 in chapter",22); s.t(W-M,H-22,"34%",22,a="rm"); ims.append(("Reading",s.save("4-reading")))
# 5 muse
s=S(); s.status(); s.title("Muse")
s.t(M,140,"You",24,700)
y=174
for l in s.wrap("What's a quick dinner with eggs and spinach?",30,W-2*M): s.t(M,y,l,30); y+=38
y+=10; s.line(y,1); y+=30; s.t(M,y,"Muse",24,700); y+=36
for l in s.wrap("Try a spinach omelette. Cook the spinach first until it wilts, then set it aside. Pour in three beaten eggs, add the spinach and some cheese, and fold once the edges are firm. It takes about ten minutes.",30,W-2*M): s.t(M,y,l,30); y+=38
assert y<670,y
s.d.rectangle((M,680,W-M,736),outline=0,width=3); s.t(W/2,708,"Hold BOOT to talk to Muse",28,700,a="mm")
s.hints("Up/Down: scroll","","Hold: back"); ims.append(("Muse",s.save("5-muse")))
# 6 standby
s=S(); s.t(W/2,270,"Saturday",44,a="mm"); s.t(W/2,350,"December 26",64,700,a="mm")
s.d.line((W/2-40,410,W/2+40,410),fill=0,width=3)
s.battery(W/2-52,470,82); s.t(W/2-2,470,"82%",30); s.t(W/2,520,"Last synced 2:10 PM",26,a="mm")
s.t(W/2,H-50,"Press PWR to wake",24,a="mm"); ims.append(("Standby",s.save("6-standby")))
# notes
nims=[]
def sec(s,y,q): s.t(M,y,q,26,700); s.line(y+20,1)
def row(s,y,a,b,sub=None,sel=False):
    h=76 if sub else 52
    if sel: s.d.rectangle((12,y-26,W-12,y-26+h),fill=0)
    mx=W-2*M-8-s.d.textlength(b,font=font(22))-16; F=font(30,700 if sub else 400); o=a
    while s.d.textlength(a,font=F)>mx: o=o[:-1].rstrip(); a=o+"…"
    f=int(sel); s.t(M+4,y,a,30,700 if sub else 400,fill=f)
    if sub: s.t(M+4,y+33,sub,22,fill=f)
    s.t(W-M-4,y,b,22,fill=f,a="rm")
s=S(); s.status(); s.title("Notes","42 notes"); sec(s,140,"Recent")
y=192
for k,(a,b,c) in enumerate([("Kitchen shelf plan","2:05 PM","Projects"),("Voice note: garden ideas","11:20 AM","Inbox"),("Trip packing list","Yesterday","Travel"),("Sourdough schedule","Dec 23","Recipes")]):
    row(s,y,a,b,c,k==0); y+=82
y+=6; sec(s,y,"Folders"); y+=50
for a,b in [("Inbox","5"),("Projects","14"),("Recipes","12"),("Travel","11")]: row(s,y,a,b); y+=48
assert y-20<H-48,y
s.hints("Up/Down: move","Press: open","Hold: back"); nims.append(("Notes",s.save("7-notes")))
s=S(); s.status(); s.title("Projects","14 notes"); s.line(116,1); y=152
for k,(a,b,c) in enumerate([("Kitchen shelf plan","2:05 PM","Two oak shelves above the counter"),("Bike repair log","Dec 22","Replaced the rear brake pads"),("Photo backup","Dec 19","Copy the old laptop first"),("Garden beds","Dec 14","Three raised beds by the fence"),("Desk lamp fix","Dec 9","The switch is loose, not the bulb"),("Reading list","Dec 2","Walden, then something shorter"),("Paint colors","Nov 28","Hallway: warm white")]):
    row(s,y,a,b,c,k==0); y+=84
s.t(W/2,H-66,"1 to 7 of 14",20,a="mm")
s.hints("Up/Down: move","Press: open","Hold: back"); nims.append(("Folder",s.save("8-folder")))
s=S(); s.t(M,24,"Projects",22); s.t(W-M,24,"Page 1 of 2",22,a="rm"); s.line(47,2,0,W)
s.t(M,86,"Kitchen shelf plan",40,700); s.t(M,126,"Changed today, 2:05 PM",22); y=174
def para(q,x=M,w=400,size=30,lh=38):
    global y
    for l in s.wrap(q,size,W-M-x,w): s.t(x,y,l,size,w); y+=lh
para("Two oak shelves above the counter, deep enough for dinner plates."); y+=16
s.t(M,y,"Measurements",32,700); y+=44
for q in ["Wall space is 118 cm wide","Leave 40 cm above the counter"]:
    s.d.ellipse((M+4,y-4,M+12,y+4),fill=0); para(q,M+28); y+=4
y+=12; s.t(M,y,"To buy",32,700); y+=44
for q,on in [("Oak boards",True),("Four brackets",False),("Wall anchors",False)]: s.box(M,y,on); para(q,M+42); y+=6
y+=10; y0=y-18; para("Check for pipes before drilling near the sink.",M+22); s.d.rectangle((M,y0,M+5,y-20),fill=0)
assert y-18<H-48,y
s.hints("Up/Down: page","Hold: back"); nims.append(("Note",s.save("9-note")))
# recordings
rims=[]
def lst(y,items,sel=0):
    for k,(a,b,c) in enumerate(items): row(s,y,a,b,c,k==sel); y+=82
    return y
def acts(y,items,sel=0):
    for k,(a,b) in enumerate(items):
        f=int(k==sel)
        if f: s.d.rectangle((12,y-27,W-12,y+27),fill=0)
        s.t(M+4,y,a,30,700,fill=f); s.t(W-M-4,y,b,22,fill=f,a="rm"); y+=56
    assert y-28<=H-48,y
def ptxt(y,q,size=30,lh=38,w=400):
    for l in s.wrap(q,size,W-2*M,w): s.t(M,y,l,size,w); y+=lh
    return y
s=S(); s.status(); s.d.rectangle((M,190,W-M,470),fill=0)
s.d.ellipse((W/2-16,232,W/2+16,264),fill=1); s.t(W/2,320,"Recording",52,700,fill=1,a="mm"); s.t(W/2,400,"0:20",52,fill=1,a="mm")
s.t(W/2,540,"Release BOOT to stop",32,700,a="mm"); s.t(W/2,590,"5 minute limit",26,a="mm")
rims.append(("Recording",s.save("10-recording")))
s=S(); s.status(1); s.title("Recordings","5 saved"); s.line(116,1)
lst(152,[("Today, 2:12 PM","0:24","Note: transcribing now"),("Garden ideas","1:08","Note: saved to Inbox"),("Buy milk, call Sam","0:07","Todo: 2 items added"),("Shelf measurements","0:41","Note: saved to Inbox"),("Weekend plans","2:15","Note: saved to Inbox")],1)
s.hints("Up/Down: move","Press: open","Hold: back"); rims.append(("List, with Wi-Fi",s.save("11-recordings-wifi")))
s=S(); s.status(2,net=False); s.title("Recordings","6 saved"); s.line(116,1)
s.d.rectangle((M,130,W-M,206),outline=0,width=2); s.t(M+16,154,"No Wi-Fi",24,700); s.t(M+16,184,"2 will be transcribed when it's back",22)
lst(248,[("Today, 2:08 PM","0:12","Todo: waiting for Wi-Fi"),("Today, 1:31 PM","0:52","Note: waiting for Wi-Fi"),("Garden ideas","1:08","Note: saved to Inbox"),("Buy milk, call Sam","0:07","Todo: 2 items added"),("Shelf measurements","0:41","Note: saved to Inbox"),("Weekend plans","2:15","Note: saved to Inbox")])
s.hints("Up/Down: move","Press: open","Hold: back"); rims.append(("List, no Wi-Fi",s.save("12-recordings-offline")))
s=S(); s.status(); s.title("Garden ideas"); s.t(M,126,"Today, 11:20 AM, 1:08 long",24); s.t(M,160,"Saved to Inbox",24,700); s.line(186,1)
y=ptxt(222,"Put the tomatoes along the south fence this year, since they get the most sun there. Move the herbs closer to the kitchen door. Ask Priya which compost worked for the raised beds.")
s.line(536,1); s.t(M,560,"Audio is deleted on Jan 25",22); acts(608,[("Open note",""),("Play audio","1:08"),("Delete audio","note is kept")])
s.hints("Up/Down: move","Press: select","Hold: back"); rims.append(("Transcribed",s.save("13-recording-done")))
s=S(); s.status(2,net=False); s.title("Today, 1:31 PM"); s.t(M,126,"0:52 long",24); s.t(M,160,"Waiting for Wi-Fi",24,700); s.line(186,1)
y=ptxt(222,"The audio is safe on the SD card. It will be transcribed next time inkpad is awake and has Wi-Fi.")
s.line(514,1); acts(554,[("Play audio","0:52"),("Save as","Note"),("Try now","no Wi-Fi"),("Delete recording","")])
s.hints("Up/Down: move","Press: select","Hold: back"); rims.append(("Waiting, no Wi-Fi",s.save("14-recording-waiting")))
s=S(); s.status(1); s.title("Today, 2:12 PM"); s.t(M,126,"0:24 long",24); s.t(M,160,"Couldn't transcribe",24,700); s.line(186,1)
y=ptxt(222,"Gemini didn't accept the key. Check it in Setup, then try again."); y=ptxt(y+14,"The audio is safe on the SD card.")
s.line(514,1); acts(554,[("Try again",""),("Play audio","0:24"),("Save as","Note"),("Delete recording","")])
s.hints("Up/Down: move","Press: select","Hold: back"); rims.append(("Failed",s.save("15-recording-failed")))
# sheet
def sheet_(ims,name):
    n=(len(ims)+2)//3
    sheet=Image.new("L",(3*W+160,n*(H+70)+60),205); d=ImageDraw.Draw(sheet)
    for i,(t,im) in enumerate(ims):
        x=40+(i%3)*(W+40); yy=70+(i//3)*(H+70)
        d.text((x,yy-32),t,font=font(32,700),fill=0,anchor="lm"); sheet.paste(im.convert("L"),(x,yy))
    sheet.save(f"{OUT}/{name}.png")
sheet_(ims+nims+rims,"all-screens"); sheet_(rims,"recording-screens"); sheet_(nims,"notes-screens")
