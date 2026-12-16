-- 每一帧重新绘制
local r = math.max(1,math.min(width,height)/10)
for i=0,11 do
  clear(0x102238)
  local x = r + (width-1-2*r)*i/11
  local y = height-1-r-(height-1-2*r)*math.abs(math.sin(i*math.pi/5.5))
  fill_circle(x,y,r,0x3be7b0)
  show(100)
end
