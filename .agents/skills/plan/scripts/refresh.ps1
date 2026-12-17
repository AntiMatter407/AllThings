# Sync the current branch with its git upstream without committing or pushing.
# Exit codes: 0 = updated or already current, 1 = failed/conflict, 2 = diverged.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
if (Test-Path Variable:PSNativeCommandUseErrorActionPreference) {
    $PSNativeCommandUseErrorActionPreference = $false
}

function Invoke-Git {
    param([Parameter(Mandatory)][string[]]$Arguments)
    $previousErrorAction = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($script:WorkspaceRoot) {
            $output = & git -c color.ui=false -C $script:WorkspaceRoot @Arguments 2>&1
        } else {
            $output = & git -c color.ui=false @Arguments 2>&1
        }
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previousErrorAction
    }
    [pscustomobject]@{
        ExitCode = $exitCode
        Text = ((@($output | ForEach-Object { $_.ToString() })) -join "`n").TrimEnd()
    }
}

function Stop-Refresh {
    param([string]$Status, [string]$Message, [int]$Code = 1)
    Write-Output "${Status}: $Message"
    exit $Code
}

function Get-CommitCount {
    param([string]$Range)
    $result = Invoke-Git @('rev-list', '--count', $Range)
    if ($result.ExitCode -ne 0) { return '?' }
    return $result.Text.Trim()
}

$root = Invoke-Git @('rev-parse', '--show-toplevel')
if ($root.ExitCode -ne 0) {
    Stop-Refresh 'REFRESH_FAILED' 'not inside a git worktree'
}
$script:WorkspaceRoot = $root.Text.Trim()

$branch = Invoke-Git @('symbolic-ref', '--quiet', '--short', 'HEAD')
if ($branch.ExitCode -ne 0) {
    Stop-Refresh 'REFRESH_FAILED' 'detached HEAD; check out a branch first'
}
$branchName = $branch.Text.Trim()

$remote = Invoke-Git @('config', '--get', "branch.$branchName.remote")
$upstream = Invoke-Git @('rev-parse', '--abbrev-ref', '--symbolic-full-name', '@{u}')
if ($remote.ExitCode -ne 0 -or -not $remote.Text.Trim() -or $upstream.ExitCode -ne 0) {
    Stop-Refresh 'REFRESH_FAILED' "branch '$branchName' has no upstream; configure one before refreshing"
}
$remoteName = $remote.Text.Trim()
$upstreamName = $upstream.Text.Trim()

Write-Output "REFRESH: branch=$branchName upstream=$upstreamName"
$fetch = Invoke-Git @('fetch', '--quiet', $remoteName)
if ($fetch.ExitCode -ne 0) {
    Stop-Refresh 'REFRESH_FAILED' "git fetch $remoteName failed: $($fetch.Text)"
}

$local = Invoke-Git @('rev-parse', '--verify', 'HEAD')
$remoteTip = Invoke-Git @('rev-parse', '--verify', $upstreamName)
if ($local.ExitCode -ne 0 -or $remoteTip.ExitCode -ne 0) {
    Stop-Refresh 'REFRESH_FAILED' "could not resolve local or remote commit for $upstreamName"
}
$localHash = $local.Text.Trim()
$remoteHash = $remoteTip.Text.Trim()

$trackedChanges = Invoke-Git @('status', '--porcelain', '--untracked-files=no')
$allChanges = Invoke-Git @('status', '--porcelain')
$hasTrackedChanges = -not [string]::IsNullOrWhiteSpace($trackedChanges.Text)
$hasChanges = -not [string]::IsNullOrWhiteSpace($allChanges.Text)

if ($localHash -eq $remoteHash) {
    $note = if ($hasChanges) { 'local working tree has uncommitted changes (not committed or pushed).' } else { 'working tree is clean.' }
    Write-Output "NO_REMOTE_PROGRESS: $upstreamName is already at $($localHash.Substring(0, 12)); $note"
    exit 0
}

$localIsAncestor = Invoke-Git @('merge-base', '--is-ancestor', $localHash, $remoteHash)
$remoteIsAncestor = Invoke-Git @('merge-base', '--is-ancestor', $remoteHash, $localHash)

if ($remoteIsAncestor.ExitCode -eq 0) {
    $ahead = Get-CommitCount "$remoteHash..$localHash"
    Write-Output "NO_REMOTE_PROGRESS: $upstreamName has no new commits; local branch is ahead by $ahead commit(s). Refresh does not push."
    exit 0
}

if ($localIsAncestor.ExitCode -ne 0) {
    if ($localIsAncestor.ExitCode -eq 1 -and $remoteIsAncestor.ExitCode -eq 1) {
        $localAhead = Get-CommitCount "$remoteHash..$localHash"
        $remoteAhead = Get-CommitCount "$localHash..$remoteHash"
        Write-Output "REFRESH_DIVERGED: local is ahead by $localAhead commit(s) and $upstreamName is ahead by $remoteAhead commit(s). No merge, rebase, commit or push was attempted."
        exit 2
    }
    Stop-Refresh 'REFRESH_FAILED' "could not compare local HEAD with $upstreamName"
}

$newCommits = Get-CommitCount "$localHash..$remoteHash"
$stashCreated = $false
if ($hasTrackedChanges) {
    $stashMessage = 'plan-refresh ' + (Get-Date -Format 'yyyyMMdd-HHmmss')
    $stash = Invoke-Git @('stash', 'push', '--quiet', '--message', $stashMessage)
    if ($stash.ExitCode -ne 0) {
        Stop-Refresh 'REFRESH_FAILED' "could not preserve local changes with git stash: $($stash.Text)"
    }
    $stashCreated = $true
}

$fastForward = Invoke-Git @('merge', '--ff-only', '--quiet', $remoteHash)
if ($fastForward.ExitCode -ne 0) {
    if ($stashCreated) {
        $restore = Invoke-Git @('stash', 'pop', '--index', '--quiet')
        if ($restore.ExitCode -ne 0) {
            Write-Output "REFRESH_FAILED: fast-forward failed and local changes could not be restored cleanly; they remain in git stash. $($fastForward.Text)"
            exit 1
        }
    }
    Stop-Refresh 'REFRESH_FAILED' "could not fast-forward to $upstreamName`: $($fastForward.Text)"
}

if ($stashCreated) {
    $restore = Invoke-Git @('stash', 'pop', '--index', '--quiet')
    if ($restore.ExitCode -ne 0) {
        Write-Output "REFRESH_CONFLICT: local branch is at $($remoteHash.Substring(0, 12)) but local changes conflict with the updated files. Resolve them manually; the local changes remain in git stash. Nothing was pushed. $($restore.Text)"
        exit 1
    }
}

Write-Output "REFRESH_UPDATED: $upstreamName advanced by $newCommits commit(s); local branch is now at $($remoteHash.Substring(0, 12)). Local changes were preserved. Refresh does not commit or push."
exit 0
