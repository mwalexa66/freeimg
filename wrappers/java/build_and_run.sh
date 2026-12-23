#!/bin/sh
set -e
mkdir -p out
javac -encoding UTF-8 -d out com/freeimg/FreeImg.java com/freeimg/FreeImgDemo.java
java -Dfile.encoding=UTF-8 --enable-native-access=ALL-UNNAMED -cp out com.freeimg.FreeImgDemo
rm -rf out
