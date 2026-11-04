# 2026-11-04, run39's revives-far (2 of 2 runs): right after the revive the companion went
# "to pick up the Shotgun (1 m, at ... 210.2)": the host's new shotgun. What the server gives a
# player comes to a client's game first as an item with no owner where he stands, his pick-up
# of it a moment later; the companion took it for loot. revives-far-loot catches that moment
# by chance only. Here it comes again and again: the companion with its pistol only (a
# shotgun is better), the host 1.5 m from it, and the host is given a shotgun 8 times (each
# taken away again 2 s later). Expected (fixed: loot must lie with no owner 1.5 s first): it
# never goes for one. The A side (gift-loot-a, COOP_TEST_OLD_LOOT=1) takes loot at once.
@{
    Name = "gift-loot-a"
    Tags = @("companion")
    SummaryRu = "(A: старое правило добычи) Хосту рядом с компаньоном 8 раз выдают дробовик (на миг 'ничей' у клиента): компаньон не тянется к нему"
    Session = @{ Fixture = "new:rescue"; Companion = $true; ReadyCommands = @("coop_god 2"); Env = @{ COOP_TEST_OLD_LOOT = "1" } }
    Params = @{ At = @(1737.0, 1960.0); Gifts = 8 }
    Body = {
        param($P)
        $a = $P.At
        $pt = '{x=' + $a[0] + ',y=' + $a[1] + ',z=0}'
        Step "the companion with its pistol only, the host 1.5 m from it" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_god 2"
            Send-Game host '#function AtGiftKill(p) local k=0; for _,e in ipairs(System.GetEntitiesInSphere(p,400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end return k end'
            Send-Game host ('#System.LogAlways("[CHK] shot within 400 m: "..AtGiftKill(' + $pt + '))')
            Pause-Game 2
            $mQ = New-Mark
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.3; g_gameRules.game:MovePlayer(c.id,p,{x=0,y=0,z=0}); local h={x=' + ($a[0] + 1.5) + ',y=' + $a[1] + ',z=0}; h.z=System.GetTerrainElevation(h)+0.3; g_gameRules.game:MovePlayer(g_localActorId,h,{x=0,y=0,z=0}); System.LogAlways("[CHK] placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mQ)) "the companion on the road, the host 1.5 m off"
            Send-Game companion ('#local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.3; System.GetEntity(g_localActorId):SetWorldPos(p)')
            # (following the host, 1.5 m off: loot is looked for then; on hold it is not)
            Send-Agent "follow" | Out-Null
            Pause-Game 3
            Send-Game host ('#System.LogAlways("[CHK] shot again: "..AtGiftKill(' + $pt + '))')
            # (the host's too: the server gives a player what the host has and he lacks, "gets X like the host")
            $mR = New-Mark
            Send-Game host '#function AtGiftStrip() local c=System.GetEntityByName("Companion"); local n=""; for _,pl in ipairs({c,System.GetEntity(g_localActorId)}) do for _,k in ipairs({"FY71","SCAR","SMG","Shotgun","DSG1","GaussRifle","Hurricane","MOAC","MOAR"}) do local id=pl.inventory:GetItemByClass(k); if id then System.RemoveEntity(id); n=n.." "..pl:GetName()..":"..k end end end; if not c.inventory:GetItemByClass("SOCOM") then ItemSystem.GiveItem("SOCOM",c.id,false); n=n.." (a SOCOM given)" end; return n end'
            Send-Game host '#System.LogAlways("[CHK] rifles removed:"..AtGiftStrip())'
            [void](Wait-Log host '^\[CHK\] rifles removed' 5 $mR)
            # (a first shotgun to the host, given to the companion too by the catch-up, both taken: never given again so)
            Send-Game host '#ItemSystem.GiveItem("Shotgun",g_localActorId,false)'
            Pause-Game 5
            Send-Game host '#System.LogAlways("[CHK] rifles removed again:"..AtGiftStrip())'
            Pause-Game 3
            $mH = New-Mark
            Send-Game companion '#local p=System.GetEntity(g_localActorId); local id=p.inventory:GetCurrentItemId(); local e=id and System.GetEntity(id); local s=""; for _,k in ipairs({"FY71","SCAR","SMG","Shotgun","DSG1","GaussRifle","Hurricane","MOAC","MOAR"}) do if p.inventory:GetItemByClass(k) then s=s.." "..k end end; System.LogAlways("[CHK] in its hand: "..(e and e.class or "none").."; rifles:"..s)'
            $h = Wait-Log companion '^\[CHK\] in its hand: (\S+); rifles:(.*)' 5 $mH
            Require ($h -and $h.Match.Groups[2].Value.Trim() -eq '') ("no rifle left to it: " + $(if ($h) { $h.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            $script:m = New-Mark
        }
        Step "the host is given a shotgun $($P.Gifts) times by it" {
            for ($i = 1; $i -le $P.Gifts; $i++) {
                Send-Game host '#ItemSystem.GiveItem("Shotgun",g_localActorId,false); System.LogAlways("[CHK] gift")'
                Pause-Game 2
                Send-Game host '#local n=System.GetEntity(g_localActorId); local id=n.inventory:GetItemByClass("Shotgun"); if id then System.RemoveEntity(id) end'
                Pause-Game 1.5
            }
            Pause-Game 2
            $m = $script:m
            $gifts = Count-Log host '^\[CHK\] gift' $m
            $go = @(Find-Log companion '^\[CoopAgent\] goes to pick up the (\S+)' $m -All)
            $gone = @(Find-Log companion '^\[CoopAgent\] picked up the Shotgun \(gone from the ground\)' $m -All)
            $back = @(Find-Log host '^\[CoopInv\] Companion gets (\S+) like the host' $m -All)
            $crash = Count-Log companion 'CRASH DETECTED' $m
            $mC = New-Mark
            Send-Game companion '#System.LogAlways("[CHK] its game goes on")'
            $alive = Wait-Log companion '^\[CHK\] its game goes on' 8 $mC
            Check $true ("gifts $gifts; it went for: " + $(if ($go.Count) { ($go | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' }) -join ' | ' } else { 'nothing' }) + "; 'gone from the ground': $($gone.Count); given to it like the host: $($back.Count)")
            Require ($gifts -ge $P.Gifts -and $back.Count -eq 0) "all $($P.Gifts) gifts made ($gifts), none caught up to the companion ($($back.Count))"
            Check ($go.Count -eq 0) "it never went for the host's new shotgun ($($go.Count))"
            Check ($crash -eq 0 -and $null -ne $alive) "its game did not crash (crash lines $crash, answers after: $($null -ne $alive))"
        }
    }
}
