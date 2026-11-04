# 2026-11-04, the user's Mine game: 27-31 fps on average in co-op, fine in single player.
# A measurement, not a pass/fail: the host's frames a second at the user's Mine_04 checkpoint
# (a copy of his campaign), 1920x1080 window (as his screen), no -devmode (as his game), no
# companion (perf-mine-alone). Here: the companion in the game, holding by the host, first at its
# frame limit (coop_agent_fps 20: it ran at 16 in the user's game), then limited to 10.
@{
    Name = "perf-mine-view"
    Tags = @("diag")
    SummaryRu = "Замер FPS хоста: компаньон рядом и виден / его модель спрятана в игре хоста / снова видна"
    Session = @{ Fixture = "save:mine1104"; Campaign = "56c79107e0d7a6ff"; Companion = $true; NoDevMode = $false
        Cvars = @{ r_Width = 1920; r_Height = 1080; r_VSync = 0 }
        ReadyCommands = @("coop_god 2", "coop_test_framelog 1") }
    Params = @{ Settle = 20; Window = 75 }
    Body = {
        param($P)
        # frames a second of both games (coop_test_framelog: a line each 5 s), the processes' CPU,
        # the processor's clock, the 3D engine of the graphics chip, over $Sec seconds
        $measure = {
            param([int]$Sec, [string]$Label)
            $procs = @(Get-CimInstance Win32_Process -Filter "name='Crysis.exe'")
            $compIds = @($procs | Where-Object { $_.CommandLine -like '*coop_agent 1*' } | ForEach-Object { [int]$_.ProcessId })
            $hostIds = @($procs | Where-Object { $_.CommandLine -notlike '*coop_agent 1*' } | ForEach-Object { [int]$_.ProcessId })
            $cpu0 = @{}
            foreach ($id in $compIds + $hostIds) { $gp = Get-Process -Id $id -ErrorAction SilentlyContinue; if ($gp) { $cpu0[$id] = $gp.TotalProcessorTime.TotalSeconds } }
            $m = New-Mark
            $t0 = Get-Date
            $perf = @(); $freq = @(); $gpuAll = @(); $gpuHost = @(); $gpuComp = @()
            for ($i = 0; $i -lt [math]::Floor($Sec / 5); $i++) {
                Pause-Game 5
                $pinfo = Get-CimInstance Win32_PerfFormattedData_Counters_ProcessorInformation -Filter "Name='_Total'"
                $perf += [int]$pinfo.PercentProcessorPerformance
                $freq += [int]$pinfo.ProcessorFrequency
                $eng = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine | Where-Object { $_.Name -like '*engtype_3D*' })
                $gpuAll += [int](($eng | Measure-Object -Property UtilizationPercentage -Sum).Sum)
                $gpuHost += [int](($eng | Where-Object { $hid = $_.Name; @($hostIds | Where-Object { $hid -like "pid_$($_)_*" }).Count } | Measure-Object -Property UtilizationPercentage -Sum).Sum)
                $gpuComp += [int](($eng | Where-Object { $cn = $_.Name; @($compIds | Where-Object { $cn -like "pid_$($_)_*" }).Count } | Measure-Object -Property UtilizationPercentage -Sum).Sum)
            }
            $wall = ((Get-Date) - $t0).TotalSeconds
            $cores = { param($ids) $s = 0.0; foreach ($id in $ids) { $gp = Get-Process -Id $id -ErrorAction SilentlyContinue; if ($gp -and $cpu0.ContainsKey($id)) { $s += $gp.TotalProcessorTime.TotalSeconds - $cpu0[$id] } }; [math]::Round($s / $wall, 2) }
            $ws = { param($ids) $s = 0; foreach ($id in $ids) { $gp = Get-Process -Id $id -ErrorAction SilentlyContinue; if ($gp) { $s += $gp.WorkingSet64 } }; [int]($s / 1MB) }
            $hf = @(Find-Log host '^\[CoopFrames\] ([0-9.]+) frames a second' $m -All | ForEach-Object { [double]$_.Match.Groups[1].Value })
            $cf = @(Find-Log companion '^\[CoopFrames\] ([0-9.]+) frames a second' $m -All | ForEach-Object { [double]$_.Match.Groups[1].Value })
            $avg = { param($a) if ($a.Count) { [math]::Round((($a | Measure-Object -Average).Average), 1) } else { 'n/a' } }
            $mm = { param($a) if ($a.Count) { "$((($a | Measure-Object -Minimum).Minimum))-$((($a | Measure-Object -Maximum).Maximum))" } else { '' } }
            $hits = Count-Log host '^\[Coop\] (HIT|DAMAGE) ' $m
            $text = "$Label | host fps $(& $avg $hf) ($(& $mm $hf), $($hf.Count) x 5 s) | companion fps $(& $avg $cf) ($($cf.Count) x 5 s) | CPU cores used: host $(& $cores $hostIds), companion $(& $cores $compIds) | processor $(& $avg $perf)% of base clock, $(& $avg $freq) MHz | GPU 3D: all $(& $avg $gpuAll)%, host $(& $avg $gpuHost)%, companion $(& $avg $gpuComp)% | memory MB: host $(& $ws $hostIds), companion $(& $ws $compIds) | fight lines $hits"
            Write-Step "PERF $text"
            return [pscustomobject]@{ Text = $text; HostSamples = $hf.Count; HostFps = (& $avg $hf); CompanionFps = (& $avg $cf) }
        }
        Step "the host stands at the checkpoint, the companion holds by him ($($P.Settle) s to settle)" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_god 2"
            Send-Game host "coop_test_framelog 1"
            Send-Game companion "coop_test_framelog 1"
            Send-Agent "hold" | Out-Null
            Pause-Game $P.Settle
        }
        Step "the companion seen, then its body hidden in the host's game, then seen again" {
            Send-Game host '#local c=System.GetEntityByName("Companion"); local h=System.GetEntity(g_localActorId); local a=c:GetWorldPos(); local b=h:GetWorldPos(); System.LogAlways(string.format("[CHK] companion %.1f m from the host", math.sqrt((a.x-b.x)^2+(a.y-b.y)^2+(a.z-b.z)^2)))'
            $r1 = & $measure 40 "companion visible"
            Check $true $r1.Text
            Send-Game host '#System.GetEntityByName("Companion"):Hide(1); System.LogAlways("[CHK] companion hidden here")'
            Pause-Game 5
            $r2 = & $measure 40 "companion hidden in the host's game"
            Check $true $r2.Text
            Send-Game host '#System.GetEntityByName("Companion"):Hide(0); System.LogAlways("[CHK] companion shown here")'
            Pause-Game 5
            $r3 = & $measure 40 "companion visible again"
            Check $true $r3.Text
            $d = Find-Log host '^\[CHK\] companion ([0-9.]+) m from the host'
            Check $true ("distance: " + $(if ($d) { $d.Match.Groups[1].Value } else { '?' }) + " m")
            Check ($r1.HostSamples -ge 5 -and $r2.HostSamples -ge 5) "frames counted"
        }
    }
}
