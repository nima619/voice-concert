# CrowdChoir (VST3)

Turns a lead vocal into a crowd singing along in a concert hall.
Insert it on the vocal track; "Dry Vocal Level" keeps the singer, "Crowd Level" brings the crowd.

Build: GitHub Actions (see .github/workflows/build.yml) or locally:
    cmake -B build -A x64
    cmake --build build --config Release --target CrowdChoir_VST3
Install: copy the CrowdChoir.vst3 folder to C:\Program Files\Common Files\VST3\
