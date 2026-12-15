-- Client-only deterministic camera route. No SDK, permissions changes or gameplay policy inputs.
local objs, armed, epoch, last, frames, lost, hidden={},false,nil,-1,0,0,false
local function log(s) triggerServerEvent("route:log",resourceRoot,s) end
local actors,lastStep={},-1
local function place(i)
    local a=(i%12)*math.pi/6
    local r=55+math.floor((i-1)/12)*105
    local x,y=1500+r*math.cos(a),-2550+r*math.sin(a)
    local v
    if i%3==0 then v=createVehicle(400,x,y,14) else v=createPed(7,x,y,14) end
    if not v then log("failed actor") armed=false return end
    setElementCollisionsEnabled(v,false)
    setElementFrozen(v,true)
    actors[i]=v
end
local function mutate(t)
    local step=math.floor(t/500)
    if step==lastStep then return end
    lastStep=step
    local n=step%20
    if n%5==0 then
        local i=12+math.floor(n/5)
        destroyElement(actors[i])
        place(i)
    end
    setElementPosition(actors[1],n%2==0 and 1490 or 2020,-2550,14)
    setElementPosition(actors[3],1500,-2550+(n%10)*43,14)
end
local priorLap=-1
local area,zoneStep,entered,left,changes=nil,-1,0,0,0
local function region()
    local args={1500,-2550}
    for i=0,63 do
        local a=2*math.pi*i/64
        local radius=124+8*math.cos(5*a)
        args[#args+1]=1500+radius*math.cos(a)
        args[#args+1]=-2550+radius*math.sin(a)
    end
    area=createColPolygon(unpack(args))
    if not area then log("failed region") armed=false return end
    addEventHandler("onClientColShapeHit",area,function(e)
        if getElementType(e)=="object" then entered=entered+1 end
    end,false)
    addEventHandler("onClientColShapeLeave",area,function(e)
        if getElementType(e)=="object" then left=left+1 end
    end,false)
end
local function zone(t)
    local target=math.floor(t/50)
    while zoneStep<target do
        zoneStep=zoneStep+1
        local shift=math.cos((zoneStep%40)*math.pi/20)
        if not setColPolygonPointPosition(area,1,1628+shift*12,-2550) then
            log("failed boundary") armed=false return
        end
        changes=changes+1
    end
end
local function cleanup()
    if isElement(area) then destroyElement(area) end
    for _,v in ipairs(actors) do if isElement(v) then destroyElement(v) end end
    for _,v in ipairs(objs) do if isElement(v) then destroyElement(v) end end
    objs={}
    setCameraMatrix(1481,-1760,110,1510,-1630,15)
end
local function camera(t)
    local a=t*math.pi/5000
    setCameraMatrix(1500+110*math.cos(a),-2550+74*math.sin(a),47.25,1500,-2550,13.25)
end
addEventHandler("onClientResourceStart",resourceRoot,function()
    log("joined")
    local w,h=guiGetScreenSize()
    local s=dxGetStatus()
    log(("ready width=%d height=%d cap=%d fx=%s draw=%s"):format(w,h,tonumber(getFPSLimit()) or -1,tostring(s.SettingFXQuality),tostring(s.SettingDrawDistance)))
end)
addEvent("route:arm",true)
addEventHandler("route:arm",resourceRoot,function() armed=true log("armed") end)
addEventHandler("onClientMinimize",root,function() if epoch then lost=lost+1 log("interrupted minimize") end end)
addEventHandler("onClientPreRender",root,function()
    if not armed then return end
    if not isMTAWindowFocused() then
        if not epoch then return end
        if not hidden then lost=lost+1 log("interrupted focus") end
        hidden=true
    else hidden=false end
    if #objs<4608 then
        camera(0)
        for i=1,48 do
            local idx=(#objs*1543)%4608
            local obj=createObject(1238,1500+(idx%72-35.5)*5,-2550+(math.floor(idx/72)-31.5)*5,13.25)
            if not obj then log("failed object") armed=false return end
            setElementCollisionsEnabled(obj,false)
            setElementFrozen(obj,true)
            objs[#objs+1]=obj
        end
        if #objs==4608 then
            for i=1,48 do place(i) end
            region()
            epoch=getTickCount()
            log("built=4608 actors="..#actors)
        end
        return
    end
    local t=getTickCount()-epoch
    mutate(t)
    camera(t)
    local lap=math.floor(t/10000)
    if lap~=last then
        log(("lap=%d frames=%d elapsed=%d focusLosses=%d"):format(lap,frames,t,lost))
        frames=0
        last=lap
    end
    if lap~=priorLap then
        log(("zoneLap=%d updates=%d entered=%d left=%d"):format(lap,changes,entered,left))
        changes,entered,left=0,0,0
        priorLap=lap
    end
    zone(t)
    frames=frames+1
    if t>=252500 then
        armed=false
        cleanup()
        log("finished")
    end
end)
addEventHandler("onClientResourceStop",resourceRoot,cleanup)
