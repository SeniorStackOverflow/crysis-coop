# companion-sunk-copy crashes the host in CryScriptSystem+0x3CE57 every time its flat spot search
# reaches {1650,2170}: Physics.RayWorldIntersection's binding reads the collider of a hit with no
# null check. Which ray gives a hit with no collider? The mod's own Lua has the same rays with
# static, rigid and sleeping rigid. One kind at a time over that grid, every ray written down
# before it goes, so the last line says which one it was. A crash here is the answer, not a defect.
@{
    Name = "probe-ray-null-collider"
    Tags = @("diag")
    SummaryRu = "Диагностика: какой луч Physics.RayWorldIntersection даёт попадание без объекта и роняет игру"
    Session = @{ Fixture = "new:rescue"; Companion = $false }
    Params = @{ Center = @(1650, 2170) }
    Body = {
        param($P)
        Step "the rays, a kind at a time" {
            Pause-Game 8
            Send-Game host ('#AtC={' + $P.Center[0] + ',' + $P.Center[1] + '}')
            Send-Game host '#function AtRays(tag,types,top) local n,hits=0,0; for dx=-48,48,6 do for dy=-48,48,6 do local x,y=math.floor(AtC[1]+dx),math.floor(AtC[2]+dy); local z0=System.GetTerrainElevation({x=x,y=y,z=0}); if top then local w=CryAction.GetWaterInfo({x=x,y=y,z=z0+0.2}); System.LogAlways(string.format("[CHK] ray %s top %d %d terrain %.2f water %s",tag,x,y,z0,tostring(w))); n=n+1; if Physics.RayWorldIntersection({x=x,y=y,z=z0+30},{x=0,y=0,z=-30.6},1,types,g_localActorId,nil,g_HitTable)>0 then hits=hits+1 end else for i=0,7 do local cx,cy=math.cos(i*0.785),math.sin(i*0.785); System.LogAlways(string.format("[CHK] ray %s side %d %d %d terrain %.2f",tag,x,y,i,z0)); n=n+1; if Physics.RayWorldIntersection({x=x,y=y,z=z0+1.2},{x=6*cx,y=6*cy,z=0},1,types,g_localActorId,nil,g_HitTable)>0 then hits=hits+1 end end end end end System.LogAlways(string.format("[CHK] kind %s done: %d rays, %d with a hit",tag,n,hits)) end'
            $kinds = @(
                @{ Tag = "side-static"; Types = "ent_static"; Top = "false" },
                @{ Tag = "side-rigid"; Types = "ent_rigid"; Top = "false" },
                @{ Tag = "side-sleeping"; Types = "ent_sleeping_rigid"; Top = "false" },
                @{ Tag = "side-terrain"; Types = "ent_terrain"; Top = "false" },
                @{ Tag = "top-static"; Types = "ent_static"; Top = "true" },
                @{ Tag = "top-rigid"; Types = "ent_rigid"; Top = "true" },
                @{ Tag = "top-sleeping"; Types = "ent_sleeping_rigid"; Top = "true" },
                @{ Tag = "top-terrain"; Types = "ent_terrain"; Top = "true" },
                @{ Tag = "top-water"; Types = "512"; Top = "true" },
                @{ Tag = "top-all"; Types = "ent_static+ent_rigid+ent_sleeping_rigid+512"; Top = "true" }
            )
            foreach ($k in $kinds) {
                $m = New-Mark
                Send-Game host ('#AtRays("' + $k.Tag + '",' + $k.Types + ',' + $k.Top + ')')
                $d = Wait-Log host ('^\[CHK\] kind ' + $k.Tag + ' done: (\d+) rays, (\d+) with a hit') 30 $m
                Check ($null -ne $d) ($k.Tag + ": " + $(if ($d) { $d.Text -replace '^\[CHK\] ', '' } else { 'no end line: the last [CHK] ray line in at_host.log is the one' }))
                if (-not $d) { break }
            }
        }
    }
}
