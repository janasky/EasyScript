$esc = "E:\code\lang\EasyScript\esc\esc.exe"
$dir = "E:\code\lang\EasyScript\_probe3"
New-Item -ItemType Directory -Force -Path $dir | Out-Null

$cases = [ordered]@{
  'C1_forNoParen'   = "array a = [10, 20]`nfor i, v in a {`n    print(f`"{i}:{v}`")`n}"
  'C2_forParen'     = "array a = [10, 20]`nfor (i, v) in a {`n    print(f`"{i}:{v}`")`n}"
  'C3_forParenOne'  = "array a = [10, 20]`nfor (v) in a {`n    print(v)`n}"
  'C4_matchExpr'    = "string s = match 2 { 1: `"one`"; 2: `"two`"; default: `"many`" }`nprint(s)"
  'C5_switchExpr'   = "string s = switch 2 { case 1: `"one`"; default: `"many`" }`nprint(s)"
  'C6_until'        = "int i = 0`nuntil i >= 3 {`n    i += 1`n}"
  'C7_fullSlice'    = "array a = [1, 2, 3]`narray b = a[..]"
  'C8_colonSlice'   = "array a = [1, 2, 3]`narray b = a[:]"
  'C9_headSlice'    = "array a = [1, 2, 3]`narray b = a[:2]"
  'C10_tailSlice'   = "array a = [1, 2, 3]`narray b = a[1:]"
}

foreach ($k in $cases.Keys) {
  $p = Join-Path $dir "$k.esc"
  Set-Content -Path $p -Value $cases[$k] -Encoding UTF8
  $out = & $esc $p 2>&1
  $rc = $LASTEXITCODE
  if ($rc -eq 0) { "OK    $k  => " + (($out | Where-Object { $_ -notmatch '^$' }) -join ' | ') }
  else { "FAIL  $k  => " + (($out | Where-Object { $_ -match 'error|FAIL' } | Select-Object -First 2) -join ' / ') }
}
Remove-Item $dir -Recurse -Force
