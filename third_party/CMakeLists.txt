# Third-party libraries compiled from source (v0.78), without the project
# warnings. Licenses: qrcodegen/LICENSE (MIT), zxing-cpp/LICENSE (Apache-2.0).
add_library(og_qrcodegen STATIC qrcodegen/qrcodegen.cpp)
target_include_directories(og_qrcodegen SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# v0.99.21: ZXing-C++ v3.2.2 (QR code reader only, Apache-2.0): implementation
# is C++20, public API is C++17 compatible so the rest of ORIGENESIS stays on
# C++17. Replaces quirc for photo-grade QR decoding.
add_library(og_zxing STATIC
  zxing-cpp/src/Barcode.cpp
  zxing-cpp/src/BarcodeFormat.cpp
  zxing-cpp/src/BinaryBitmap.cpp
  zxing-cpp/src/BitArray.cpp
  zxing-cpp/src/BitMatrix.cpp
  zxing-cpp/src/BitMatrixIO.cpp
  zxing-cpp/src/BitSource.cpp
  zxing-cpp/src/CharacterSet.cpp
  zxing-cpp/src/ConcentricFinder.cpp
  zxing-cpp/src/Content.cpp
  zxing-cpp/src/ECI.cpp
  zxing-cpp/src/Error.cpp
  zxing-cpp/src/GlobalHistogramBinarizer.cpp
  zxing-cpp/src/GridSampler.cpp
  zxing-cpp/src/GTIN.cpp
  zxing-cpp/src/HRI.cpp
  zxing-cpp/src/HybridBinarizer.cpp
  zxing-cpp/src/JSON.cpp
  zxing-cpp/src/LocalGrid.cpp
  zxing-cpp/src/MultiFormatReader.cpp
  zxing-cpp/src/PerspectiveTransform.cpp
  zxing-cpp/src/ReadBarcode.cpp
  zxing-cpp/src/ReedSolomon.cpp
  zxing-cpp/src/ResultPoint.cpp
  zxing-cpp/src/TextDecoder.cpp
  zxing-cpp/src/Utf.cpp
  zxing-cpp/src/WhiteRectDetector.cpp
  zxing-cpp/src/qrcode/QRBitMatrixParser.cpp
  zxing-cpp/src/qrcode/QRCodecMode.cpp
  zxing-cpp/src/qrcode/QRDataBlock.cpp
  zxing-cpp/src/qrcode/QRDecoder.cpp
  zxing-cpp/src/qrcode/QRDetector.cpp
  zxing-cpp/src/qrcode/QRErrorCorrectionLevel.cpp
  zxing-cpp/src/qrcode/QRFormatInformation.cpp
  zxing-cpp/src/qrcode/QRReader.cpp
  zxing-cpp/src/qrcode/QRVersion.cpp
)
target_include_directories(og_zxing SYSTEM PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/zxing-cpp/src
  ${CMAKE_CURRENT_SOURCE_DIR}/zxing-cpp
)
target_compile_definitions(og_zxing PRIVATE ZXING_INTERNAL)
target_compile_features(og_zxing PRIVATE cxx_std_20 PUBLIC cxx_std_17)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(og_qrcodegen PRIVATE -w)
  target_compile_options(og_zxing PRIVATE -w)
endif()
