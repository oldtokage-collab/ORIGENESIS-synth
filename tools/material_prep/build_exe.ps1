# Builds dist\ORIGENESIS_MaterialPrep.exe (needs Python 3.10+ with tkinter, the python.org installer has it).
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
python -m pip install --upgrade pyinstaller
$icon = Resolve-Path ..\..\store\icon\origenesis.ico  # of the file, and packed in for the window (matprep/gui.py)
python -m PyInstaller --onefile --windowed --clean --name ORIGENESIS_MaterialPrep --icon $icon --add-data "${icon};." material_prep.py
Write-Host "Built: $PSScriptRoot\dist\ORIGENESIS_MaterialPrep.exe"
