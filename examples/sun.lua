-- 按画布比例画海上日落
local w, h = width, height
local horizon = math.floor(h*0.6)
clear(0xffb181)
fill_circle(w*0.6, horizon, math.min(w,h)*0.27, 0xfff2ac)
rect(0,horizon,w,h,0x166785)
for i=1,8 do
  local x = w*(0.6+math.sin(i*2)*0.06)
  local r = w*(9-i)/36
  line(x-r,horizon+i*h/23,x+r,horizon+i*h/23,0xffd296)
end
