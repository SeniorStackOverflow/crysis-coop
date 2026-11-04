# The user's game of 2026-10-26: on Harbor's pier at (2389,2946,102) the companion
# "gets down where it is (hidden crouching)" and the next line has it at z 96. Is there
# a hole in the deck there? The deck and the terrain, ray by ray, as maps: none.
# (Its crouching part went: coop_test_key crouch does nothing with the bot on, SteerInput
# clears the key each frame. How it got under: companion-pier-lowfps.)
@{
    Name = "probe-pier-hole"
    Tags = @("diag")
    SummaryRu = "Диагностика: карта настила причала Harbor вокруг места падения компаньона (игра 26.10)"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Body = {
        param($P)
        Step "the maps" {
            Pause-Game 5
            Send-Game host '#function AtMapRow(y,x0,x1,st) local a={}; local b={}; local x=x0; while x<=x1 do local n=Physics.RayWorldIntersection({x=x,y=y,z=103.5},{x=0,y=0,z=-15},1,ent_static,g_localActorId,nil,g_HitTable); local c="."; if n>0 and g_HitTable[1] then local z=g_HitTable[1].pos.z; if z>=101 then c="#" elseif z>=97 then c="=" else c=":" end end; table.insert(a,c); n=Physics.RayWorldIntersection({x=x,y=y,z=103.5},{x=0,y=0,z=-15},1,ent_terrain,g_localActorId,nil,g_HitTable); c="."; if n>0 and g_HitTable[1] then if g_HitTable[1].pos.z>=101 then c="^" else c="v" end end; table.insert(b,c); x=x+st end; System.LogAlways(string.format("[CHK] deck y=%.2f |%s| terrain |%s|",y,table.concat(a),table.concat(b))) end'
            $mM = New-Mark
            Send-Game host '#System.LogAlways("[CHK] coarse map: x 2370..2410 by 0.5"); local y=2965; while y>=2925 do AtMapRow(y,2370,2410,0.5); y=y-0.5 end; System.LogAlways("[CHK] coarse done")'
            [void](Wait-Log host '^\[CHK\] coarse done' 20 $mM)
            Send-Game host '#System.LogAlways("[CHK] fine map: x 2384..2394 by 0.25"); local y=2950; while y>=2940 do AtMapRow(y,2384,2394,0.25); y=y-0.25 end; System.LogAlways("[CHK] fine done")'
            [void](Wait-Log host '^\[CHK\] fine done' 20 $mM)
            Check $true "the maps are in at_host.log"
        }
    }
}
