"""Rebuild the original generic PNG artwork (Pillow, no network required)."""
from pathlib import Path
from PIL import Image, ImageDraw
out = Path(__file__).resolve().parents[1] / 'assets/icons'
out.mkdir(parents=True, exist_ok=True)
for kind, color in [('host','#4ccfa3'),('switch','#57a6f8'),('router','#f8b65b'),('ap','#b493f6'),('other','#8ba0b5'),('cloud','#8ba0b5'),('power','#f0ce68'),('city','#69c9bc'),('building','#73a8f1'),('room','#c5a4f6'),('rack','#f0b768')]:
 im=Image.new('RGBA',(192,128));d=ImageDraw.Draw(im)
 def rect(box,fill,outline=color,w=3):d.rounded_rectangle(box,7,fill,outline,w)
 if kind=='host':
  rect((31,15,161,91),'#1a3044');rect((40,23,152,78),'#224c60');d.line((80,94,80,108,59,112,133,112,111,108,111,94),fill=color,width=5)
 elif kind=='switch':
  rect((14,35,178,100),'#1c334b');d.polygon([(15,35),(38,15),(156,15),(178,35)],fill='#304f6a',outline=color,width=3)
  for i in range(8):d.rectangle((25+i*17,57,36+i*17,73),fill='#091620',outline=color,width=2)
  for x in [26,40,54]:d.ellipse((x,85,x+4,89),fill=color)
 elif kind=='router':
  # Conventional round router with four directional routing arrows.
  d.ellipse((23,36,169,117),fill='#6b4521',outline=color,width=4)
  d.rectangle((25,53,167,78),fill='#6b4521')
  d.ellipse((23,13,169,94),fill='#243b50',outline=color,width=4)
  for start,end,head in [((94,48),(94,24),[(84,34),(94,24),(104,34)]),
                         ((97,61),(97,83),[(87,73),(97,83),(107,73)]),
                         ((81,53),(44,53),[(54,44),(44,53),(54,62)]),
                         ((109,53),(148,53),[(138,44),(148,53),(138,62)])]:
   d.line((start,end),fill=color,width=5);d.line(head,fill=color,width=5)
 elif kind=='other':
  # A generic component, rather than another network chassis.
  for x in (65,86,107,128):
   d.line((x,13,x,35),fill=color,width=5);d.line((x,94,x,116),fill=color,width=5)
  for y in (43,64,85):
   d.line((24,y,49,y),fill=color,width=5);d.line((143,y,168,y),fill=color,width=5)
  rect((45,29,147,99),'#243a50',w=4)
  rect((64,44,128,84),'#172838',w=3)
  d.ellipse((89,56,103,70),fill=color)
 elif kind=='cloud':
  for box in [(14,57,77,108),(40,27,109,100),(84,16,151,104),(118,46,181,108)]:
   d.ellipse(box,fill='#294459',outline=color,width=3)
  d.rounded_rectangle((42,57,154,108),8,fill='#294459')
  d.line((44,108,151,108),fill=color,width=3)
 elif kind=='power':
  rect((49,7,143,121),'#263c4c',w=4)
  for y in (23,57,91):
   d.ellipse((73,y-5,119,y+23),fill='#102330',outline=color,width=2)
   d.line((86,y+2,86,y+10),fill=color,width=3);d.line((106,y+2,106,y+10),fill=color,width=3)
 elif kind=='ap':
  rect((35,69,157,107),'#243a50');d.line((50,69,45,24),fill=color,width=6);d.line((141,69,147,24),fill=color,width=6)
  for b in [(63,15,129,68),(76,29,116,66)]:d.arc(b,200,340,fill=color,width=4)
  d.ellipse((91,55,101,65),fill=color)
 elif kind=='rack':
  rect((44,5,148,123),'#132536');
  for y in range(17,110,23):
   rect((53,y,139,y+17),'#29445b');d.line((62,y+8,115,y+8),fill=color,width=3);d.ellipse((127,y+6,131,y+10),fill='#72eab1')
 elif kind in ('building','city'):
  for x,y in [(18,50),(68,14),(122,35)]:
   rect((x,y,x+47,117),'#253e54')
   for yy in range(y+12,110,19):
    for xx in (x+10,x+28):d.rectangle((xx,yy,xx+8,yy+8),fill=color)
 else:
  rect((15,12,177,116),'#1f3549');d.line((70,12,70,69,15,69),fill=color,width=4);d.line((120,116,120,57,177,57),fill=color,width=4)
 im.resize((96,64),Image.Resampling.LANCZOS).save(out/(kind+'.png'))
# Original schematic backgrounds used when a PKT points at installation-only art.
from random import Random
rng=Random(17)
bg=out.parent/'backgrounds';bg.mkdir(exist_ok=True)
for kind in ('intercity','city','building','room'):
 im=Image.new('RGB',(1280,800),'#111e2b');d=ImageDraw.Draw(im)
 if kind in ('intercity','city'):
  for x in range(0,1280,128):
   for y in range(0,800,100):
    fill=rng.choice(['#21384a','#284054','#243d48','#1e3941'])
    d.rounded_rectangle((x+14,y+14,x+112,y+84),12,fill=fill,outline='#365167',width=2)
    if kind=='city':
     for ox,oy in [(22,22),(67,22),(22,55),(67,55)]:d.rectangle((x+ox,y+oy,x+ox+26,y+oy+18),fill='#34576b')
  for x in range(0,1280,128):d.line((x,0,x,800),fill='#587080',width=3)
  for y in range(0,800,100):d.line((0,y,1280,y),fill='#587080',width=3)
  if kind=='intercity':
   d.polygon([(0,550),(180,470),(320,520),(410,400),(600,470),(730,340),(950,420),(1100,350),(1280,370),(1280,450),(1100,430),(970,490),(740,420),(620,550),(410,480),(330,600),(180,550),(0,630)],fill='#1c526c')
 else:
  d.rectangle((35,35,1245,765),fill='#1f3344',outline='#a6bfd0',width=7)
  if kind=='building':
   d.rectangle((45,345,1235,455),fill='#142638')
   for x in (240,490,780,1030):
    d.line((x,40,x,320),fill='#9bb4c4',width=6);d.line((x,480,x,760),fill='#9bb4c4',width=6)
   for x1,x2 in ((40,150),(190,400),(440,700),(740,970),(1010,1240)):
    d.line((x1,345,x2,345),fill='#9bb4c4',width=5);d.line((x1,455,x2,455),fill='#9bb4c4',width=5)
  else:
   for x in range(40,1240,40):d.line((x,40,x,760),fill='#2b4356')
   for y in range(40,760,40):d.line((40,y,1240,y),fill='#2b4356')
 im.save(bg/(kind+'.png'))
