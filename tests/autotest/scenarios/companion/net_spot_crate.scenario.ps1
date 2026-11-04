# The place the rescue from under the map puts it (companion-under-pier): one line
# at chest height for what stands there, so something lower behind the host was no
# obstacle, and the floor ray went through it to the ground: the companion put inside
# a low crate, a low car's body (that threw the car before, or pressed it through the
# ground; the review). Here, fixture harbor1025: a heavy box right where it goes
# first, behind the host. Expected before: put inside the box: FAIL. Fixed: elsewhere.
@{
    Name = "companion-net-spot-crate"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Возврат из-под карты: компаньона не ставит внутрь ящика за спиной хоста"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ HostAt = @(2385.0, 2936.0, 102.6); Under = @(2388.0, 2944.0, 95.0); Crate = "storage/military.army_box_metal_big125"; Back = 8; Clear = 1.0 }
    Body = {
        param($P)
        Step "the host on the deck, a box behind him, the companion under it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $h = $P.HostAt; $u = $P.Under
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + ($h[0] + 2) + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0})')
            Pause-Game 3
            $mC = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Crate + '"); local p=g_localActor:GetWorldPos(); local d=g_localActor:GetDirectionVector(1); local a={x=p.x-d.x*2.5,y=p.y-d.y*2.5,z=p.z+0.1}; e:SetWorldPos(a); e:AwakePhysics(1); local mn,mx=e:GetLocalBBox(); System.LogAlways(string.format("[CHK] the box at %.2f %.2f %.2f, %.2f m high",a.x,a.y,a.z,mx.z-mn.z))')
            $script:box = Wait-Log host '^\[CHK\] the box at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+), ([\d.]+) m high' 10 $mC
            Require ($null -ne $script:box) "the box is behind the host"
            Check $true ($script:box.Text -replace '^\[CHK\] ', '')
            Pause-Game 2
            $script:m = New-Mark
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $u[0] + ',y=' + $u[1] + ',z=' + $u[2] + '})')
        }
        Step "it is put back clear of the box" {
            $put = Wait-Log host 'Companion fell out of the world: put back at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' $P.Back $script:m
            Require ($null -ne $put) "the host's game put it back"
            Check $true ($put.Text -replace '^\[CoopAgent\] ', '')
            $dx = [double]$put.Match.Groups[1].Value - [double]$script:box.Match.Groups[1].Value
            $dy = [double]$put.Match.Groups[2].Value - [double]$script:box.Match.Groups[2].Value
            $d = [Math]::Sqrt($dx * $dx + $dy * $dy)
            Check ($d -ge $P.Clear) ("{0:N2} m from the box (at least {1})" -f $d, $P.Clear)
        }
        Send-Agent "fire on" | Out-Null
    }
}
