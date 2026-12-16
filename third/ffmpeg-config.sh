# The small part of FFmpeg RASTER needs: reading clips (H.264, HEVC, MPEG-4, MJPEG,
# MPEG-2, VP8/9, ProRes in MP4/MOV/MKV/AVI) and writing MPEG-4 MP4 recordings.
# Used by the build (trimui/build.sh) and the tests. Pass extra flags after it.
FF_CONFIG="--disable-everything --disable-autodetect --disable-programs --disable-doc --disable-network
 --disable-avdevice --disable-avfilter --disable-postproc --disable-swresample --disable-debug
 --enable-static --disable-shared --enable-pic
 --enable-avcodec --enable-avformat --enable-avutil --enable-swscale
 --enable-protocol=file
 --enable-demuxer=mov,matroska,avi,mpegps,mpegts,m4v,h264,hevc
 --enable-decoder=h264,hevc,mpeg4,h263,mjpeg,mpeg1video,mpeg2video,vp8,vp9,prores
 --enable-parser=h264,hevc,mpeg4video,mpegvideo,mjpeg,vp8,vp9
 --enable-encoder=mpeg4
 --enable-muxer=mp4"
