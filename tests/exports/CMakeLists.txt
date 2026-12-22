
add_executable(FreyaExportsConsumer ExportsConsumer.cpp)
target_compile_features(FreyaExportsConsumer PRIVATE cxx_std_26)
target_link_libraries(FreyaExportsConsumer PRIVATE Freya::Freya)
freya_copy_runtime_dlls(FreyaExportsConsumer)

if (WIN32)
    find_program(FREYA_DUMP_TOOL NAMES objdump llvm-objdump)
    set(FREYA_DUMP_ARGS -p)
elseif (APPLE)
    find_program(FREYA_DUMP_TOOL NAMES nm llvm-nm)
    set(FREYA_DUMP_ARGS -gU)
else ()
    find_program(FREYA_DUMP_TOOL NAMES nm llvm-nm)
    set(FREYA_DUMP_ARGS -D --defined-only)
endif ()
if (NOT FREYA_DUMP_TOOL)
    message(FATAL_ERROR
            "FREYA_BUILD_SHARED needs objdump (Windows) or nm to check exports")
endif ()

set(FREYA_EXPORT_EXPECT
        AbstractApplication AdvanceBlend1DPhase AdvanceBlend1DTimes
        AdvanceBlend2DPhase AdvanceBlend2DTimes AnimCondition AnimEventRing
        AnimGraph AnimGraphBuilder AnimLodHz AnimLodMinHz
        ApplyAnimationQuality ApplyBloomQuality ApplyLookAt ApplyShadowQuality
        ApplySsaoQuality ApplyVsmSettings GetVsmSettings BakeClip BillboardDraw
        BlendAdditive BlendLocalPoses
        BlendMasked BoneMask BuildMeshLodIndexSets BuildSharedVertexLocks Camera
        CancelRootTranslationXZ CapturePoseWorldDebug CaptureSkeletonDebug
        CollectClipEvents CollectFiredClipEvents ConsumeAnimLodTick DebugDraw
        DebugViewNeedsShadowData DebugViewNeedsSsao DrivePlanarLocomotion
        EffectiveLightRange EngineOptionsBuilder EnsureDefaultFootstepEvents
        EvaluateBlend1D EvaluateBlend2D EvaluateSkeletonPose ExtractRootDelta
        FindJointIndex FindRootJoint FontAtlas FreyaExtension
        GpuAnimationSystem GpuBakePack GpuClipKey GpuSkeletonKey IFrameStage
        IPlatform IntegrateRootMotion IsDeferredDebugActive JointTRS
        LightService LightingTechniqueRegistry LocalPose LocalToGlobal
        LocalToGlobalInto MakeAreaLight MakeDirectionalLight MakeGpuClipHeader
        MakePointLight MakeSpotLight MaterialBuilder MaterialPool
        MaterialTechniqueRegistry MeshPool PackBakedClips PackBoneMask
        PackClipJointsFloat PackClipJointsQuant PackQuatSmallestThree
        PackRestJointsFloat PackRestJointsQuant PackSkeleton ParticleEmitter
        PoseToSkinMatrices PoseToSkinMatricesInto PostProcess
        PostProcessBuilder PrepareSkinnedModelFromFile PreparedModel
        PreparedSkinnedModel Renderer RendererAdvanced ResolveBlend1D
        ResolveBlend2D RestLocalPose RestLocalPoseInto RibbonEmitter
        SampleBaked SampleClip SampleClipInto ScaledExtent Scene
        SceneTransform ShaderCompiler SolveTwoBoneIK SplineRope
        SubmeshModelTransform TexturePool ToGpuFloatJoint ToGpuQuantJoint
        UiContext UiDraw UiModelPreview UiRect UiStyle UpdateAnimLodTier
        UploadTicket Window WindowOptionsBuilder WriteBlend1DTimesFromPhase
        WriteBlend2DTimesFromPhase)

set(FREYA_EXPORT_FORBID
        BloomPass DeferredCompressedPass RenderFrameContext)

add_test(NAME FreyaExports.SymbolTable
        COMMAND ${CMAKE_COMMAND}
                "-DFREYA_LIB=$<TARGET_FILE:Freya>"
                "-DFREYA_DUMP_COMMAND=${FREYA_DUMP_TOOL};${FREYA_DUMP_ARGS}"
                "-DFREYA_EXPECT=${FREYA_EXPORT_EXPECT}"
                "-DFREYA_FORBID=${FREYA_EXPORT_FORBID}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckFreyaExports.cmake)
set_tests_properties(FreyaExports.SymbolTable PROPERTIES
        LABELS "unit;exports")

add_test(NAME FreyaExports.ConsumerLinks COMMAND FreyaExportsConsumer)
set_tests_properties(FreyaExports.ConsumerLinks PROPERTIES
        LABELS "unit;exports")
