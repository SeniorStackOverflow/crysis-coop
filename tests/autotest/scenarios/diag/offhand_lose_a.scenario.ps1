# 2026-11-04, run39's regression: the companion's game crashed in COffHand::EndPickUpItem
# (CItem::PlayAnimationEx through a freed item): the left hand kept a plain pointer to the
# main hand's weapon while it reached for one on the ground, and that weapon was removed
# meanwhile. Here the removal is made certain: the companion's rifles are taken away on the
# server (its pistol left in its hand), a shotgun is put by it, and its own game is told
# (coop_test_offhand_lose 1) to keep its left hand out 1.5 s more on the pick-up: as the
# hand reaches out, the host removes the pistol on the server, as a real game would.
# (A client's own removal of a networked item is refused: the first try changed nothing.)
# Expected (fixed): "[Coop] the main hand's item N is gone", no crash, the shotgun picked up
# and in its inventory on the server. The A side (offhand-lose-a, COOP_TEST_OLD_OFFHAND=1)
# keeps the plain pointer: a crash, or the game going on with a freed item.
@{
    Name = "offhand-lose-a"
    Tags = @("companion", "crash")
    SummaryRu = "(A: старый указатель) Оружие в правой руке компаньона удаляется, пока левая рука поднимает дробовик: игра не падает, дробовик поднят"
    Session = @{ Fixture = "new:rescue"; Companion = $true; ReadyCommands = @("coop_god 2"); Env = @{ COOP_TEST_OLD_OFFHAND = "1" } }
    Params = @{ At = @(1737.0, 1960.0); Watch = 40 }
    Body = {
        param($P)
        $a = $P.At
        $pt = '{x=' + $a[0] + ',y=' + $a[1] + ',z=0}'
        Step "the companion on the open road with its pistol only" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_god 2"
            Send-Game host '#function AtLoseKill(p) local k=0; for _,e in ipairs(System.GetEntitiesInSphere(p,400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end return k end'
            $mK = New-Mark
            Send-Game host ('#System.LogAlways("[CHK] shot within 400 m: "..AtLoseKill(' + $pt + '))')
            [void](Wait-Log host '^\[CHK\] shot within 400 m' 10 $mK)
            Pause-Game 2
            $mQ = New-Mark
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.3; g_gameRules.game:MovePlayer(c.id,p,{x=0,y=0,z=0}); local h={x=' + $a[0] + ',y=' + ($a[1] - 6) + ',z=0}; h.z=System.GetTerrainElevation(h)+0.3; g_gameRules.game:MovePlayer(g_localActorId,h,{x=0,y=0,z=0}); System.LogAlways("[CHK] placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mQ)) "the companion on the road, the host 6 m off"
            Send-Game companion ('#local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.3; System.GetEntity(g_localActorId):SetWorldPos(p)')
            Pause-Game 3
            Send-Game host ('#System.LogAlways("[CHK] shot again: "..AtLoseKill(' + $pt + '))')
            $mR = New-Mark
            # (the host's too: the server gives a player what the host has and he lacks, "gets X like the host")
            Send-Game host '#local c=System.GetEntityByName("Companion"); local n=""; for _,pl in ipairs({c,System.GetEntity(g_localActorId)}) do for _,k in ipairs({"FY71","SCAR","SMG","Shotgun","DSG1","GaussRifle","Hurricane","MOAC","MOAR"}) do local id=pl.inventory:GetItemByClass(k); if id then System.RemoveEntity(id); n=n.." "..pl:GetName()..":"..k end end end; if not c.inventory:GetItemByClass("SOCOM") then ItemSystem.GiveItem("SOCOM",c.id,false); n=n.." (a SOCOM given)" end; System.LogAlways("[CHK] its rifles removed:"..n)'
            $r = Wait-Log host '^\[CHK\] its rifles removed:(.*)' 5 $mR
            Check $true ("rifles: " + $(if ($r) { $r.Match.Groups[1].Value } else { 'no line' }))
            Pause-Game 5
            $back = @(Find-Log host '^\[CoopInv\] Companion gets (\S+) like the host' $mR -All)
            Check $true ("given back meanwhile: " + $(if ($back.Count) { ($back | ForEach-Object { $_.Match.Groups[1].Value }) -join ', ' } else { 'nothing' }))
            $mH = New-Mark
            Send-Game companion '#local p=System.GetEntity(g_localActorId); local id=p.inventory:GetCurrentItemId(); local e=id and System.GetEntity(id); System.LogAlways("[CHK] in its hand: "..(e and e.class or "none"))'
            $h = Wait-Log companion '^\[CHK\] in its hand: (\S+)' 5 $mH
            Require ($h -and $h.Match.Groups[1].Value -notmatch '^(none|FY71|SCAR|SMG|Shotgun|DSG1|GaussRifle|Hurricane|MOAC|MOAR)$') ("its pistol (no rifle) in its main hand: " + $(if ($h) { $h.Match.Groups[1].Value } else { 'no line' }))
        }
        Step "a shotgun by it, its main hand's item removed as the left hand reaches out" {
            Send-Game companion "coop_test_offhand_lose 1"
            Pause-Game 0.5
            $script:m = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local q=c:GetWorldPos(); local p={x=q.x+0.5,y=q.y+2.5,z=0}; p.z=System.GetTerrainElevation(p)+0.4; local e=System.SpawnEntity({class="Shotgun",name="LoseShotgun",position=p,orientation={x=0,y=1,z=0}}); System.LogAlways("[CHK] a shotgun by it: "..tostring(e and e:GetName()))'
            Require ($null -ne (Wait-Log host '^\[CHK\] a shotgun by it: LoseShotgun' 5 $script:m)) "the shotgun lies 2.5 m from it"
            $l = Wait-Log companion '^\[CoopTest\] the left hand reaches for (\S+): the main hand holds (\S+) \((\d+)\), the hand back in (\d+) ms' $P.Watch $script:m
            Require ($l -and $l.Match.Groups[2].Value -ne 'none') ("the left hand reached out, its main hand holds: " + $(if ($l) { $l.Text -replace '^\[CoopTest\] ', '' } else { 'no line' }))
            # (at once: the hand is back in 2 s or so)
            $mX = New-Mark
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local id=c.inventory:GetItemByClass("' + $l.Match.Groups[2].Value + '"); if id then System.RemoveEntity(id) end; System.LogAlways("[CHK] removed on the server: ' + $l.Match.Groups[2].Value + ' "..tostring(id))')
            $x = Wait-Log host '^\[CHK\] removed on the server: (\S+) (\S+)' 5 $mX
            Require ($x -and $x.Match.Groups[2].Value -ne 'nil') ("the host removed it: " + $(if ($x) { $x.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
        Step "after it" {
            $m = $script:m
            $got = Wait-Log companion '^\[CoopAgent\] picked up the Shotgun' 12 $m
            Pause-Game 3
            $mA = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local id=c.inventory:GetItemByClass("Shotgun"); System.LogAlways(string.format("[CHK] after: its shotgun on the server %s, health %d", tostring(id ~= nil), c.actor:GetHealth()))'
            $after = Wait-Log host '^\[CHK\] after: its shotgun on the server (\S+), health (-?\d+)' 5 $mA
            $mC = New-Mark
            Send-Game companion '#System.LogAlways("[CHK] its game goes on")'
            $alive = Wait-Log companion '^\[CHK\] its game goes on' 8 $mC
            $gone = @(Find-Log companion '^\[Coop\] the main hand''s item \d+ is gone' $m -All)
            $crash = Count-Log companion 'CRASH DETECTED' $m
            Check ($crash -eq 0 -and $null -ne $alive) "its game did not crash (crash lines $crash, answers after: $($null -ne $alive))"
            Check ($gone.Count -ge 1) ("the left hand saw the main hand's item gone: " + $(if ($gone.Count) { $gone[0].Text -replace '^\[Coop\] ', '' } else { 'never' }))
            Check ($null -ne $got) "it picked up the shotgun"
            Check ($after -and $after.Match.Groups[1].Value -eq 'true') ("the shotgun in its inventory on the server: " + $(if ($after) { $after.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
    }
}
