# The goal of 2026-10-25: "if I am close to what it wants to blow up, it
# must not - let me step away first". Here (checkpoint harbor_03, the AA gun
# AAA_2 of Objective_91, nobody else about): the companion has a LAW and
# stands 40 m from the AA gun with a clear view of it, the host 6 m from the
# gun. It must not fire while he is there: it waits and asks him in the
# chat to step away. He steps back to it: then it fires and the gun goes.
@{
    Name = "companion-law-waits"
    Tags = @("companion", "explosives", "objectives", "safety")
    SummaryRu = "Компаньон не стреляет из гранатомёта, пока хост рядом с целью: ждёт и просит в чате отойти; хост отошёл - выстрел"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Target = "AAA_2"; At = @(2285.3, 2924.1); Range = 40; From = 4; Near = 6; Hold = 25; Wait = 90 }
    Body = {
        param($P)
        # (the AA gun AAA_2 at the start of the third AA objective: everybody
        # within 400 m shot, so only the objective makes it a target; a spot
        # about $P.Range m from it with a clear view of it past the ground and
        # what stands (not the bodies lying about), the host and the
        # companion there)
        function Set-Stage($P) {
            Send-Game host "coop_god 1"
            Pause-Game 8
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=' + $P.At[0] + ',y=' + $P.At[1] + ',z=102},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Game host '#AtH={}; function AtH.g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})} end'
            Send-Game host '#function AtH.clear(s,t,id) local a={x=s.x,y=s.y,z=s.z+1.6}; return Physics.RayWorldIntersection(a,{x=t.x-a.x,y=t.y-a.y,z=t.z-a.z},1,ent_terrain+ent_static,id,nil,g_HitTable)==0 end'
            Send-Game host '#function AtH.spot(name,r,from) local v=System.GetEntityByName(name); local p=v:GetWorldPos(); local t={x=p.x,y=p.y,z=p.z+1.5}; for _,rr in ipairs({r,r-6,r+6,r-12}) do for i=0,15 do local a=(from+i)*math.pi/8; local s=AtH.g(p.x+rr*math.cos(a),p.y+rr*math.sin(a)); if s.z>p.z-2 and s.z<p.z+6 and AtH.clear(s,t,v.id) then return s end end end end'
            $mS = New-Mark
            Send-Game host ('#local s=AtH.spot("' + $P.Target + '",' + $P.Range + ',' + $P.From + '); if s then System.LogAlways(string.format("[CHK] spot %.1f %.1f %.1f",s.x,s.y,s.z)) else System.LogAlways("[CHK] spot none") end')
            $sp = Wait-Log host '^\[CHK\] spot (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)$' 10 $mS
            # (the search found none now and then, the same game: the spot it
            # found the other times then)
            $script:spot = if ($sp) { @([double]$sp.Match.Groups[1].Value, [double]$sp.Match.Groups[2].Value, [double]$sp.Match.Groups[3].Value) } else { @(2257.0, 2952.4, 102.0) }
            Check $true ("the spot: " + ($script:spot -join ' ') + $(if ($sp) { "" } else { " (the search found none: the known one)" }))
        }
        function Set-Places($HostAt, $CompanionAt) {
            $mP = New-Mark
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($HostAt[0]),y=$($HostAt[1]),z=$($HostAt[2] + 0.5)},{x=0,y=0,z=0}); local c=System.GetEntityByName(""Companion""); g_gameRules.game:MovePlayer(c.id,{x=$($CompanionAt[0]),y=$($CompanionAt[1]),z=$($CompanionAt[2] + 0.5)},{x=0,y=0,z=0}); System.LogAlways(""[CHK] placed"")")
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mP)) "the host and the companion placed"
            # (and the host a step again a moment later: once the companion's game
            # kept him where he stood before the jump, 450 m off, for the whole test)
            Pause-Game 1.5
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($HostAt[0] + 0.3),y=$($HostAt[1]),z=$($HostAt[2] + 0.5)},{x=0,y=0,z=0})")
        }
        function Get-Arms {
            $mA = New-Mark
            Send-Game companion "coop_test_arms"
            $a = Wait-Log companion '\[CoopTest\] arms: LAW (\d) \((\d+) rockets\), C4 (\d) \((\d+) charges\), detonator (\d)' 10 $mA
            if ($a) { Check $true ($a.Text -replace '^.*\[CoopTest\] ', '') }
            return $a
        }
        Step "the companion 40 m from the AA gun with a LAW, the host 6 m from the gun" {
            Set-Stage $P
            $mG = New-Mark
            Send-Game host "coop_test_give Companion LAW"
            [void](Wait-Log host '\[CoopTest\] Companion given a LAW' 10 $mG)
            Pause-Game 3
            $a = Get-Arms
            Require ($a -and [int]$a.Match.Groups[2].Value -ge 1) "the companion has a LAW with rockets"
            # (the host by the gun, on the companion's side of it, a little aside)
            $dx = $P.At[0] - $script:spot[0]; $dy = $P.At[1] - $script:spot[1]
            $len = [Math]::Sqrt($dx * $dx + $dy * $dy)
            $h = @(($P.At[0] - $dx / $len * $P.Near + $dy / $len * 2), ($P.At[1] - $dy / $len * $P.Near - $dx / $len * 2), ($script:spot[2] + 1))
            $mZ = New-Mark
            Send-Game host ('#local p={x=' + $h[0] + ',y=' + $h[1] + ',z=0}; p.z=System.GetTerrainElevation(p); System.LogAlways(string.format("[CHK] by the gun %.1f %.1f %.1f",p.x,p.y,p.z))')
            $hz = Wait-Log host '^\[CHK\] by the gun (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mZ
            if ($hz) { $h[2] = [double]$hz.Match.Groups[3].Value }
            $script:mGo = New-Mark
            Set-Places $h $script:spot
        }
        Step "the host by the gun: no rocket, it waits and asks him to step away" {
            Pause-Game $P.Hold
            $m = $script:mGo
            $fired = @(Find-Log companion 'fires the LAW at AAA_2 \(\d' $m -All)
            $waits = @(Find-Log companion 'waits: Nomad is \d+ m from AAA_2' $m -All)
            $chat = @(Find-Log host '\[CoopChat\] Companion' $m -All)
            Check ($fired.Count -eq 0) ("no rocket while the host is by the gun ($($fired.Count))")
            Check ($waits.Count -ge 1) ("it waited for him ($($waits.Count))" + $(if ($waits.Count) { ": " + ($waits[0].Text -replace '^.*\] ', '') } else { "" }))
            Check $true ("chat lines shown translated on the host: $($chat.Count)" + $(if ($chat.Count) { ": " + ($chat[0].Text -replace '^.*\] ', '') } else { "" }))
        }
        Step "he steps back to it: the rocket, the gun destroyed" {
            $m = New-Mark
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($script:spot[0] - 2),y=$($script:spot[1] - 1.5),z=$($script:spot[2] + 0.5)},{x=0,y=0,z=0}); System.LogAlways(""[CHK] the host stepped away"")")
            $done = Wait-Log host 'Harbor\.Objective_91 -> completed' $P.Wait $m
            $fired = @(Find-Log companion 'fires the LAW at AAA_2 \(\d' $m -All)
            Check ($fired.Count -ge 1) ("it fired once he was away ($($fired.Count))")
            Check ($null -ne $done) "Objective_91 completed"
        }
    }
}
