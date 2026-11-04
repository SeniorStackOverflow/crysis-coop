# The user's game of 2026-11-01: Continue on Tank (their campaign's checkpoint) with the companion
# on: "Failed ReconfigureObject 1" at its first join, then it never got in. Here a copy of that
# campaign, the companion starts with the host's level, as in their game (no companion within
# 300 s: the session itself fails).
@{
    Name = "companion-join-user-tank"
    Tags = @("diag")
    SummaryRu = "Диагностика: кампания пользователя, продолжение на уровне Натиск: компаньон заходит в игру"
    Session = @{ Fixture = "save:tank1101"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Stay = 30 }
    Body = {
        param($P)
        Step "it is in: does it stay" {
            $m = New-Mark
            Pause-Game $P.Stay
            $bad = Count-Log companion 'Failed ReconfigureObject'
            Check ($bad -eq 0) ("Failed ReconfigureObject: {0} times" -f $bad)
            $dis = @(Find-Log companion 'Disconnect ' $m -All)
            Check ($dis.Count -eq 0) ("disconnects since it came in: {0}" -f $dis.Count)
        }
    }
}
