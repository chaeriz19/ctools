# chris-tools

# to build: (remove the task kill if its not running...)
taskkill /IM ctools.exe /F 
cd /d C:\ctools && g++ ctools.cpp -o ctools.exe -std=c++17 -O2 -Wall -static -mwindows -lgdiplus -lole32 && ctools.exe
