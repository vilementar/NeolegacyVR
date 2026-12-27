# Fix GameRenderer.cpp for VR hand rendering
$file = 'c:\\Users\\Vilementar\\Documents\\minecraft-legacy-console-edition-source-code\\MinecraftConsoles-141217\\Minecraft.Client\\GameRenderer.cpp'
$lines = Get-Content $file

# Find the line with "PIXBeginNamedEvent(0,\"Item in hand render\")"
$targetLineIndex = -1
for ($i = 0; $i -lt $lines.Length; $i++) {
    if ($lines[$i] -match 'PIXBeginNamedEvent\(0,\"Item in hand render\"\)') {
        $targetLineIndex = $i
        break
    }
}

Write-Host "Found target line at index: $targetLineIndex"

if ($targetLineIndex -gt -1) {
    # Build new lines
    $newLines = $lines[0..($targetLineIndex-1)] +
        '#ifdef _QUEST3_VR' +
        '                                // In VR, skip ItemInHandRenderer.render() as VRGuiRaycast renders the hand' +
        '                                if (!VRGuiRaycast::IsHandRenderingEnabled())' +
        '                                {' +
        '                                        PIXBeginNamedEvent(0,"Item in hand render");' +
        '                                        itemInHandRenderer->render(a);' +
        '                                        PIXEndNamedEvent();' +
        '                                }' +
        '                                // Else: VR hand rendering is enabled, render directly with skin texture' +
        '                                else if (!localplayer->ThirdPersonView())' +
        '                                {' +
        '                                        itemInHandRenderer->render(a);' +
        '                                }' +
        '#else' +
        '                                PIXBeginNamedEvent(0,"Item in hand render");' +
        '                                itemInHandRenderer->render(a);' +
        '                                PIXEndNamedEvent();' +
        '#endif'
    
    # Add remaining lines after turnOffLightLayer(a); (which is targetLineIndex+2)
    $newLines += $lines[($targetLineIndex+2)..($lines.Length-1)]
    
    Write-Host "New total lines: $($newLines.Length)"
    
    # Write back
    Set-Content $file -Value $newLines -NoNewline
    Write-Host "Done!"
} else {
    Write-Host "Target line not found!"
}


