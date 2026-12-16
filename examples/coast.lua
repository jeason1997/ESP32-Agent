-- 海岬灯塔，240×240。先铺远景，最后绘制近处的岩石和草。
gradient(0,0,240,150,0x283c72,0xff9479)
gradient(0,108,240,42,0xe38486,0xffce86)
glow(158,106,68,0xffb26a)
fill_circle(158,106,23,0xfff0b1)
for i=1,55 do
 local x,y=(i*79)%240,(i*i*31)%80
 opacity(0.2+i%5/8)
 pixel(x,y,0xfff3cd)
end
opacity(0.38)
for i=1,16 do
 local x,y=13+i*47%236,60+i*53%60
 fill_ellipse(x,y,7+i%4*6,1+i%2,0xffc8aa)
end
opacity(1)
polygon({0,113,25,99,38,105,55,94,73,107,83,106,123,130,140,141,174,138,207,117,225,120,240,110,240,154,0,154},0x966481)
polygon({0,117,31,109,58,120,76,119,113,139,137,146,188,141,202,132,227,125,240,126,240,154,0,154},0x644e78)
gradient(0,147,240,93,0xe99083,0x153655)
for i=1,150 do
 local x,y=i*41%240,148+i*13%89
 opacity(0.16+i%4/12)
 line(x,y,x+2+i%11,y,0x362c59)
end
for i=1,58 do
 local w=1+i*7%24
 local x=158+math.sin(i*4)*i/3
 opacity(1-i/79)
 line(x-w,147+i,x+w,147+i,0xffdf92)
end
opacity(1)
local rock=0x202842
polygon({0,128,16,124,31,129,63,127,79,133,90,149,105,151,126,171,96,170,79,178,54,176,33,193,0,201},rock)
polygon({63,127,79,133,90,149,105,151,126,171,101,158,82,155,76,140},0xbd7071)
polygon({34,127,42,79,54,79,62,127},0xf7d5ac)
polygon({34,127,42,79,48,79,47,127},0x9a6376)
rect(39,94,18,9,0xc95353)
rect(46,112,5,15,rock)
rect(37,76,22,4,rock)
rect(40,65,16,11,rock)
rect(42,66,12,9,0xffd779)
rect(47,66,2,10,rock)
triangle(36,65,48,54,60,65,rock)
line(48,50,48,57,rock)
opacity(0.23)
triangle(52,70,166,48,166,72,0xffef97)
opacity(0.78)
glow(49,70,22,0xffce67)
opacity(1)
for i=1,4 do
 local x,y=93+i*13,57+math.sin(i*4)*9
 quad(x-6,y-3,x-1,y-3,x,y,rock)
 quad(x,y,x+2,y-4,x+6,y-3,rock)
end
polygon({0,211,24,201,53,209,76,207,104,224,170,221,196,207,209,198,240,187,240,240,0,240},0x101c35)
for i=1,36 do
 local x=i*7%60
 local y=205+x/6
 bezier(x,y+12,x,y,x-4,y-4,x-7,y-i%17,0x101c35)
 fill_ellipse(x-7,y-i%17,1,3,0x101c35)
end
for i=1,24 do
 local x=194+i*7%48
 local y=233-(x-180)/2
 line(x,y,x+5,y-10-i%19,0x101c35)
end
