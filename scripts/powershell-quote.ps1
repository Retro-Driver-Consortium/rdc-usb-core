# Quote content for a single-quoted PowerShell literal in a child command.
function ConvertTo-SingleQuotedContent([string]$Text) {
    [System.Management.Automation.Language.CodeGeneration]::EscapeSingleQuotedStringContent($Text)
}
