-- 运行一次，显示设备当前时间的快照。未同步时只画表盘。
local d=device()
local x,y=width/2,height/2
local r=math.min(width,height)*0.43
clear(0x101c2f)
circle(x,y,r,0x627496)
local function hand(turn,a,b,c)
    local angle=turn*2*math.pi
    local dx,dy=r*math.sin(angle),-r*math.cos(angle)
    line(x+dx*a,y+dy*a,x+dx*b,y+dy*b,c)
end
for i=1,60 do
    hand(i/60,i%5==0 and 0.86 or 0.94,0.98,0xc1d5ff)
end
if d.hour then
    hand((d.hour+d.minute/60)/12,0,0.52,0xffffff)
    hand(d.minute/60,0,0.78,0x4ce5cb)
    hand(d.second/60,-0.12,0.85,0xff7951)
end
fill_circle(x,y,r*0.035,0xffc682)
