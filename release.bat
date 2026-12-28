@echo off
rem Puts this version of CTools on GitHub: commit, push and release, all named after
rem the VERSION in ctools.cpp. Your settings.ini is never uploaded.
setlocal
cd /d "%~dp0"
set "REPO=chaeriz19/ctools"
set "VERSION="
for /f %%v in ('powershell -NoProfile -Command "[regex]::Match((Get-Content ctools.cpp -Raw), 'VERSION\s+= L.([0-9.]+)').Groups[1].Value"') do set "VERSION=%%v"
if not defined VERSION echo No version found in ctools.cpp.& goto failed
where git >nul 2>&1
if errorlevel 1 echo Git is not installed.& goto failed

rem The first time, this makes C:\ctools a git folder with the history from GitHub.
rem Your own files stay as they are, only the README is taken from GitHub.
if exist .git goto ready
git init --quiet
if errorlevel 1 goto failed
git remote add origin https://github.com/%REPO%
git fetch --quiet origin
if errorlevel 1 echo Could not reach GitHub.& rmdir /s /q .git & goto failed
git symbolic-ref HEAD refs/heads/main
git reset --quiet origin/main
git branch --quiet --set-upstream-to=origin/main main
git checkout --quiet -- README.md
:ready

git ls-remote --exit-code --tags origin refs/tags/%VERSION% >nul 2>&1
if %errorlevel%==0 echo Version %VERSION% is already on GitHub. Change VERSION in ctools.cpp first.& goto failed

call build.bat
if errorlevel 1 exit /b 1

rem settings.ini stays on this PC, but no longer goes to GitHub.
git rm --quiet --cached --ignore-unmatch settings.ini
git add -f ctools.cpp ctools.exe build.bat release.bat README.md .gitignore
git diff --cached --quiet
if errorlevel 1 git commit --quiet -m "%VERSION%"
if errorlevel 1 goto failed
git push --quiet origin main
if errorlevel 1 goto failed
echo Version %VERSION% is pushed to GitHub.

where gh >nul 2>&1
if errorlevel 1 goto browser
gh release create %VERSION% ctools.exe --repo %REPO% --target main --title %VERSION% --notes ""
if errorlevel 1 goto browser
echo Release %VERSION% is online.
pause
exit /b 0

:browser
echo.
echo Last step: your browser opens the new release, with the version filled in.
echo Drag ctools.exe into it and click Publish release.
start "" "https://github.com/%REPO%/releases/new?tag=%VERSION%&title=%VERSION%&target=main"
explorer /select,"C:\ctools\ctools.exe"
pause
exit /b 0

:failed
echo.
echo The release was not finished. Copy the text above and send it to Claude.
pause
exit /b 1
