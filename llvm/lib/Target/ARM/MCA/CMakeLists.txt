add_llvm_component_library(LLVMARMTargetMCA
  ARMCustomBehaviour.cpp

  LINK_COMPONENTS
  ARMDesc
  ARMInfo
  CodeGenTypes
  MC
  MCA
  MCParser
  Support
  TargetParser

  ADD_TO_COMPONENT
  ARM
  )
