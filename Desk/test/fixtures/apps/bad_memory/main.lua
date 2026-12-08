local hog = {}
function update(dt)
  for i = 1, 200 do hog[#hog + 1] = string.rep("x", 512) .. #hog end
end
