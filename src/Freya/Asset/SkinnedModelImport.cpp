#include "Freya/Asset/SkinnedModelImport.hpp"

#include "Freya/Asset/LodPartMatch.hpp"
#include "Freya/Asset/SkinnedModelImportImpl.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "Freya/Internal/TangentSigns.hpp"
#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    namespace
    {
        using NameToJoint = std::unordered_map<std::string, std::uint32_t>;

        Mat4 toGlm(const aiMatrix4x4& m)
        {
            // Assimp stores rows contiguously; glm is column-major.
            return Transpose(MakeMat4(&m.a1));
        }

        std::string aiName(const aiString& s)
        {
            return std::string(s.C_Str());
        }

        void collectBoneNames(const aiScene* scene, NameToJoint& nameToIndex,
                              Skeleton& skeleton)
        {
            for (unsigned m = 0; m < scene->mNumMeshes; ++m)
            {
                const aiMesh* mesh = scene->mMeshes[m];
                for (unsigned b = 0; b < mesh->mNumBones; ++b)
                {
                    const auto name = aiName(mesh->mBones[b]->mName);
                    if (nameToIndex.contains(name))
                        continue;
                    const auto idx =
                        static_cast<std::uint32_t>(skeleton.names.size());
                    nameToIndex.emplace(name, idx);
                    skeleton.names.push_back(name);
                    skeleton.parents.push_back(-1);
                    skeleton.inverseBind.push_back(
                        toGlm(mesh->mBones[b]->mOffsetMatrix));
                    skeleton.restLocal.push_back(Mat4(1.f));
                    skeleton.nonBoneParent.push_back(Mat4(1.f));
                }
            }
        }

        /// Assimp only lists bones that have vertex weights. Hierarchy /
        /// animation targets without weights (Waist, Origin, rootJoint, …)
        /// must still be joints or their channels are dropped and FK breaks.
        void collectAnimationJoints(const aiScene* scene,
                                    NameToJoint&   nameToIndex,
                                    Skeleton&      skeleton)
        {
            auto addJoint = [&](const std::string& name) {
                if (name.empty() || nameToIndex.contains(name))
                    return;
                const auto idx =
                    static_cast<std::uint32_t>(skeleton.names.size());
                nameToIndex.emplace(name, idx);
                skeleton.names.push_back(name);
                skeleton.parents.push_back(-1);
                skeleton.inverseBind.push_back(Mat4(1.f));
                skeleton.restLocal.push_back(Mat4(1.f));
                skeleton.nonBoneParent.push_back(Mat4(1.f));
            };

            for (unsigned a = 0; a < scene->mNumAnimations; ++a)
            {
                const aiAnimation* anim = scene->mAnimations[a];
                for (unsigned c = 0; c < anim->mNumChannels; ++c)
                    addJoint(aiName(anim->mChannels[c]->mNodeName));
            }

            // Ensure every joint's scene ancestors are joints too.
            std::function<bool(const aiNode*)> mark =
                [&](const aiNode* node) -> bool {
                bool subtree = false;
                for (unsigned i = 0; i < node->mNumChildren; ++i)
                    subtree = mark(node->mChildren[i]) || subtree;
                const auto name    = aiName(node->mName);
                const bool isJoint = nameToIndex.contains(name);
                if (subtree || isJoint)
                    addJoint(name);
                return subtree || isJoint || nameToIndex.contains(name);
            };
            mark(scene->mRootNode);
        }

        /// Rebuild every IBM as inverse(bind global). Assimp only stores
        /// offsets for weighted bones; after inserting hierarchy/anim joints
        /// the bind globals are the source of truth and rest skin stays I.
        void finalizeHierarchyInverseBinds(Skeleton& skeleton)
        {
            const auto n = skeleton.JointCount();
            if (n == 0)
                return;

            std::vector<Mat4>                  bindGlobal(n, Mat4(1.f));
            std::vector<std::uint8_t>          done(n, 0);
            std::function<void(std::uint32_t)> compute = [&](std::uint32_t i) {
                if (done[i])
                    return;
                const auto parent = skeleton.parents[i];
                if (parent >= 0)
                    compute(static_cast<std::uint32_t>(parent));
                const Mat4 bridge = i < skeleton.nonBoneParent.size()
                                        ? skeleton.nonBoneParent[i]
                                        : Mat4(1.f);
                const Mat4 local  = skeleton.restLocal[i];
                if (parent >= 0)
                    bindGlobal[i] =
                        bindGlobal[static_cast<std::uint32_t>(parent)] *
                        bridge * local;
                else
                    bindGlobal[i] = bridge * local;
                done[i] = 1;
            };
            for (std::uint32_t i = 0; i < n; ++i)
                compute(i);

            for (std::uint32_t i = 0; i < n; ++i)
                skeleton.inverseBind[i] = Inverse(bindGlobal[i]);
        }

        void assignParentsAndRest(
            const aiNode* node, const std::int32_t parentBone,
            const Mat4& parentAccum, const NameToJoint& nameToIndex,
            Skeleton& skeleton)
        {
            const auto name  = aiName(node->mName);
            const Mat4 local = toGlm(node->mTransformation);
            if (const auto it = nameToIndex.find(name); it != nameToIndex.end())
            {
                const auto self = static_cast<std::int32_t>(it->second);
                skeleton.parents[it->second]       = parentBone;
                skeleton.restLocal[it->second]     = local;
                skeleton.nonBoneParent[it->second] = parentAccum;
                for (unsigned i = 0; i < node->mNumChildren; ++i)
                    assignParentsAndRest(node->mChildren[i], self, Mat4(1.f),
                                         nameToIndex, skeleton);
                return;
            }
            const Mat4 accum = parentAccum * local;
            for (unsigned i = 0; i < node->mNumChildren; ++i)
                assignParentsAndRest(node->mChildren[i], parentBone, accum,
                                     nameToIndex, skeleton);
        }

        /// CPU vertex data for one mesh reference. Skinned meshes get bone
        /// weights; rigid meshes keep their node-local positions with zero
        /// weights, so a skin pass cannot deform them by accident.
        PreparedSkinnedMesh buildMeshData(const aiMesh*      mesh,
                                          const bool         skinned,
                                          const NameToJoint& nameToIndex)
        {
            PreparedSkinnedMesh out;
            out.materialIndex = mesh->mMaterialIndex;
            out.vertices.resize(mesh->mNumVertices);

            for (auto i = 0u; i < mesh->mNumVertices; ++i)
            {
                const auto& aVertex = mesh->mVertices[i];
                const auto& aNormal =
                    mesh->mNormals ? mesh->mNormals[i] : aiVector3D(0, 1, 0);
                const auto& aTangent = mesh->HasTangentsAndBitangents()
                                           ? mesh->mTangents[i]
                                           : aiVector3D(1, 0, 0);
                const auto  aTextCoord =
                    mesh->HasTextureCoords(0) ? mesh->mTextureCoords[0][i]
                                              : aiVector3D(0, 0, 0);

                aiColor3D aColor(1.0, 1.0, 1.0);
                if (mesh->HasVertexColors(0))
                {
                    const auto& vc = mesh->mColors[0][i];
                    aColor         = aiColor3D(vc.r, vc.g, vc.b);
                }

                out.vertices[i] = Vertex {
                    .position = Vec3(aVertex.x, aVertex.y, aVertex.z),
                    .color    = Vec3(aColor.r, aColor.g, aColor.b),
                    .normal   = Vec3(aNormal.x, aNormal.y, aNormal.z),
                    .tangent  = Vec3(aTangent.x, aTangent.y, aTangent.z),
                    .texCoord = Vec2(aTextCoord.x, aTextCoord.y),
                    .joints   = UVec4(0),
                    .weights  = Vec4(0.f),
                };
            }

            if (skinned)
            {
                std::vector<std::uint32_t> weightCounts(mesh->mNumVertices, 0);
                for (unsigned b = 0; b < mesh->mNumBones; ++b)
                {
                    const aiBone* bone = mesh->mBones[b];
                    const auto    it   = nameToIndex.find(aiName(bone->mName));
                    if (it == nameToIndex.end())
                        continue;
                    const std::uint32_t joint = it->second;
                    for (unsigned w = 0; w < bone->mNumWeights; ++w)
                    {
                        const auto& aw   = bone->mWeights[w];
                        const auto  vi   = aw.mVertexId;
                        auto&       slot = weightCounts[vi];
                        if (slot >= 4 || aw.mWeight <= 0.f)
                            continue;
                        out.vertices[vi].joints[slot]  = joint;
                        out.vertices[vi].weights[slot] = aw.mWeight;
                        ++slot;
                    }
                }

                for (auto& v : out.vertices)
                {
                    const float sum =
                        v.weights.x + v.weights.y + v.weights.z + v.weights.w;
                    if (sum > 1e-6f)
                        v.weights /= sum;
                    else
                        v.weights = Vec4(1.f, 0.f, 0.f, 0.f);
                }
            }

            for (auto i = 0u; i < mesh->mNumFaces; ++i)
            {
                const auto& face = mesh->mFaces[i];
                for (auto j = 0u; j < face.mNumIndices; ++j)
                    out.indices.push_back(face.mIndices[j]);
            }
            ComputeTangentSigns(out.vertices, out.indices);
            return out;
        }

        static AnimationClip convertAnimation(const aiAnimation* anim,
                                              const NameToJoint& nameToIndex)
        {
            AnimationClip clip;
            clip.name       = aiName(anim->mName);
            const float tps = anim->mTicksPerSecond > 0.0
                                  ? static_cast<float>(anim->mTicksPerSecond)
                                  : 25.f;
            clip.ticksPerSecond = tps;
            clip.duration =
                static_cast<float>(anim->mDuration) / std::max(tps, 1e-6f);

            for (unsigned c = 0; c < anim->mNumChannels; ++c)
            {
                const aiNodeAnim* ch = anim->mChannels[c];
                const auto        it = nameToIndex.find(aiName(ch->mNodeName));
                if (it == nameToIndex.end())
                    continue;

                AnimationChannel out;
                out.jointIndex = it->second;
                out.translations.reserve(ch->mNumPositionKeys);
                for (unsigned i = 0; i < ch->mNumPositionKeys; ++i)
                {
                    const auto& k = ch->mPositionKeys[i];
                    out.translations.push_back(AnimationVecKey {
                        .time  = static_cast<float>(k.mTime) / tps,
                        .value = Vec3(k.mValue.x, k.mValue.y, k.mValue.z),
                    });
                }
                out.rotations.reserve(ch->mNumRotationKeys);
                for (unsigned i = 0; i < ch->mNumRotationKeys; ++i)
                {
                    const auto& k = ch->mRotationKeys[i];
                    out.rotations.push_back(AnimationQuatKey {
                        .time  = static_cast<float>(k.mTime) / tps,
                        .value = Normalize(Quat(
                            k.mValue.x, k.mValue.y, k.mValue.z, k.mValue.w)),
                    });
                }
                out.scales.reserve(ch->mNumScalingKeys);
                for (unsigned i = 0; i < ch->mNumScalingKeys; ++i)
                {
                    const auto& k = ch->mScalingKeys[i];
                    out.scales.push_back(AnimationVecKey {
                        .time  = static_cast<float>(k.mTime) / tps,
                        .value = Vec3(k.mValue.x, k.mValue.y, k.mValue.z),
                    });
                }
                clip.channels.push_back(std::move(out));
            }
            return clip;
        }

        /// State shared by the recursive node walk.
        struct NodeWalk
        {
            const aiScene*              scene       = nullptr;
            const NameToJoint*          nameToJoint = nullptr;
            const SkinnedImportOptions* options     = nullptr;
            PreparedSkinnedModel::Impl* out         = nullptr;
        };

        /// Visits one node, then its children. `attachJoint` is the nearest
        /// joint ancestor-or-self, and `accumParent` is the product of the
        /// non-joint transforms since that joint, down to the parent node.
        ///
        /// Rigid placement: world = jointGlobal[attachJoint] * accum. The
        /// skeleton's nonBoneParent already holds the same bridge, so
        /// animated joints and rigid meshes stay consistent.
        void visitNode(NodeWalk& walk, const aiNode* node,
                       const std::int32_t parentNode,
                       const std::string& parentPath, std::int32_t attachJoint,
                       const Mat4& accumParent)
        {
            const auto name  = aiName(node->mName);
            const Mat4 local = toGlm(node->mTransformation);
            const auto path =
                parentPath.empty() ? name : parentPath + "/" + name;
            const auto index =
                static_cast<std::int32_t>(walk.out->model.nodes.size());

            ModelNode modelNode;
            modelNode.name      = name;
            modelNode.parent    = parentNode;
            modelNode.restLocal = local;
            Mat4 accum          = accumParent * local;
            if (const auto it = walk.nameToJoint->find(name);
                it != walk.nameToJoint->end())
            {
                // A joint's own meshes are placed by the joint itself.
                modelNode.joint = static_cast<std::int32_t>(it->second);
                attachJoint     = modelNode.joint;
                accum           = Mat4(1.f);
            }
            walk.out->model.nodes.push_back(std::move(modelNode));

            for (unsigned i = 0; i < node->mNumMeshes; ++i)
            {
                const aiMesh* mesh     = walk.scene->mMeshes[node->mMeshes[i]];
                const bool    skinned  = mesh->mNumBones > 0;
                const auto    meshName = aiName(mesh->mName);

                const SkinnedMeshInfo info {
                    .nodeName = name,
                    .nodePath = path,
                    .meshName = meshName,
                    .skinned  = skinned,
                };
                if (walk.options->includeMesh &&
                    !walk.options->includeMesh(info))
                    continue;

                ModelSubmesh submesh;
                submesh.name    = meshName;
                submesh.node    = index;
                submesh.skinned = skinned;
                if (!skinned)
                {
                    submesh.attachJoint     = attachJoint;
                    submesh.attachTransform = accum;
                }

                walk.out->meshes.push_back(
                    buildMeshData(mesh, skinned, *walk.nameToJoint));
                walk.out->model.nodes[index].submeshes.push_back(
                    static_cast<std::uint32_t>(
                        walk.out->model.submeshes.size()));
                walk.out->model.submeshes.push_back(std::move(submesh));
            }

            for (unsigned i = 0; i < node->mNumChildren; ++i)
                visitNode(walk, node->mChildren[i], index, path, attachJoint,
                          accum);
        }

        /// The meshes of a File level, weighted to the joints of the base rig.
        struct LodFileParts
        {
            std::vector<PreparedSkinnedMesh> meshes;
            std::vector<std::string>         materials;
            std::vector<bool>                skinned;
        };

        std::string materialName(const aiScene* scene, const unsigned index)
        {
            return index < scene->mNumMaterials
                       ? aiName(scene->mMaterials[index]->GetName())
                       : std::string {};
        }

        std::expected<LodFileParts, std::string> readLodFile(
            const std::string& path, const NameToJoint& nameToJoint,
            const SkinnedImportOptions& options)
        {
            Assimp::Importer importer;
            importer.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, 4);
            const aiScene* scene = importer.ReadFile(path, kAssimpSkinnedFlags);
            if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE ||
                !scene->mRootNode)
                return std::unexpected("failed loading LOD file '" + path +
                                       "': " + importer.GetErrorString());

            LodFileParts parts;
            std::string  unknownBone;
            const auto   visit = [&](auto&& self, const aiNode* node,
                                     const std::string& parentPath) -> void {
                const auto name = aiName(node->mName);
                const auto nodePath =
                    parentPath.empty() ? name : parentPath + "/" + name;
                for (unsigned i = 0; i < node->mNumMeshes; ++i)
                {
                    const aiMesh* mesh     = scene->mMeshes[node->mMeshes[i]];
                    const bool    skinned  = mesh->mNumBones > 0;
                    const auto    meshName = aiName(mesh->mName);
                    if (options.includeMesh &&
                        !options.includeMesh({ .nodeName = name,
                                               .nodePath = nodePath,
                                               .meshName = meshName,
                                               .skinned  = skinned }))
                        continue;
                    for (unsigned b = 0; b < mesh->mNumBones; ++b)
                    {
                        const auto bone = aiName(mesh->mBones[b]->mName);
                        if (mesh->mBones[b]->mNumWeights > 0 &&
                            !nameToJoint.contains(bone))
                            unknownBone = bone;
                    }
                    parts.meshes.push_back(
                        buildMeshData(mesh, skinned, nameToJoint));
                    parts.materials.push_back(
                        materialName(scene, mesh->mMaterialIndex));
                    parts.skinned.push_back(skinned);
                }
                for (unsigned i = 0; i < node->mNumChildren; ++i)
                    self(self, node->mChildren[i], nodePath);
            };
            visit(visit, scene->mRootNode, {});

            if (!unknownBone.empty())
                return std::unexpected(
                    "LOD file '" + path + "' uses bone '" + unknownBone +
                    "', which the model does not have");
            return parts;
        }

        /// Builds `options.lods` for every mesh. Returns an error or "".
        std::string buildLodChains(PreparedSkinnedModel::Impl& impl,
                                   const NameToJoint&          nameToJoint,
                                   const SkinnedImportOptions& options)
        {
            const auto& chain = options.lods;
            const auto  count = impl.meshes.size();

            std::vector<std::string> materials;
            for (const auto& mesh : impl.meshes)
                materials.push_back(
                    materialName(impl.scene, mesh.materialIndex));

            std::vector<std::vector<MeshLod>> chains(count, chain);
            bool                              simplifies = false;
            for (std::size_t level = 0; level < chain.size(); ++level)
            {
                const auto& source = chain[level].source;
                simplifies = simplifies ||
                             std::holds_alternative<MeshLodSimplify>(source);

                if (std::holds_alternative<MeshLodImpostor>(source))
                    return "skinned models do not take impostor levels";

                if (const auto* geometry =
                        std::get_if<MeshLodGeometry>(&source))
                {
                    if (count > 1)
                        return "Geometry levels cannot tell the parts of a "
                               "model apart; use File";
                    const auto joints = impl.model.skeleton.JointCount();
                    for (const auto& v : geometry->vertices)
                    {
                        for (int n = 0; n < 4; ++n)
                        {
                            if (v.weights[n] > 0.0f && v.joints[n] >= joints)
                                return "a Geometry level refers to a joint "
                                       "outside the skeleton";
                        }
                    }
                }

                const auto* file = std::get_if<MeshLodFile>(&source);
                if (file == nullptr)
                    continue;
                auto parts = readLodFile(file->path, nameToJoint, options);
                if (!parts)
                    return parts.error();
                const auto match =
                    detail::MatchLodParts(materials, parts->materials);
                if (!match)
                    return file->path + ": " + match.error();
                for (std::size_t i = 0; i < count; ++i)
                {
                    const auto other = (*match)[i];
                    if (parts->skinned[other] !=
                        impl.model.submeshes[i].skinned)
                        return file->path +
                               ": a part is skinned in one model and rigid "
                               "in the other";
                    auto& mesh              = parts->meshes[other];
                    chains[i][level].source = MeshLodGeometry {
                        std::move(mesh.vertices), std::move(mesh.indices)
                    };
                }
            }

            // As in the automatic path: shared borders stay put.
            std::vector<std::vector<std::uint8_t>> locks(count);
            if (simplifies && count > 1)
            {
                std::vector<std::span<const Vertex>> views;
                for (const auto& mesh : impl.meshes)
                    views.emplace_back(mesh.vertices);
                locks = BuildSharedVertexLocks(views);
            }

            for (std::size_t i = 0; i < count; ++i)
            {
                auto& mesh = impl.meshes[i];
                auto  set  = BuildMeshLodSet(
                    mesh.vertices, mesh.indices, chains[i], locks[i]);
                if (!set)
                    return set.error();
                mesh.vertices    = std::move(set->vertices);
                mesh.lods        = std::move(set->lods);
                mesh.screenSizes = std::move(set->screenSizes);
            }
            return {};
        }

    } // namespace

    PreparedSkinnedModel::PreparedSkinnedModel()  = default;
    PreparedSkinnedModel::~PreparedSkinnedModel() = default;
    PreparedSkinnedModel::PreparedSkinnedModel(
        PreparedSkinnedModel&& other) noexcept = default;
    PreparedSkinnedModel& PreparedSkinnedModel::operator=(
        PreparedSkinnedModel&& other) noexcept = default;

    bool PreparedSkinnedModel::IsValid() const
    {
        return mImpl && mImpl->valid;
    }

    std::string_view PreparedSkinnedModel::Error() const
    {
        return mImpl ? std::string_view(mImpl->error) : std::string_view {};
    }

    const SkinnedModel& PreparedSkinnedModel::Description() const
    {
        static const SkinnedModel empty;
        return IsValid() ? mImpl->model : empty;
    }

    PreparedSkinnedModel PrepareSkinnedModelFromFile(
        const std::string& path, const SkinnedImportOptions& options)
    {
        PreparedSkinnedModel result;
        auto impl        = std::make_unique<PreparedSkinnedModel::Impl>();
        impl->path       = path;
        impl->lodOptions = options.lodOptions;
        impl->importer.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, 4);
        impl->scene = impl->importer.ReadFile(path, kAssimpSkinnedFlags);

        const aiScene* scene = impl->scene;
        if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE ||
            !scene->mRootNode)
        {
            impl->error  = "failed loading skinned model '" + path +
                           "': " + impl->importer.GetErrorString();
            result.mImpl = std::move(impl);
            return result;
        }

        NameToJoint nameToJoint;
        auto&       skeleton = impl->model.skeleton;
        collectBoneNames(scene, nameToJoint, skeleton);
        collectAnimationJoints(scene, nameToJoint, skeleton);
        if (skeleton.JointCount() == 0)
        {
            impl->error  = "skinned load found no bones in '" + path +
                           "'; use CreateModelFromFile for static models";
            result.mImpl = std::move(impl);
            return result;
        }

        assignParentsAndRest(scene->mRootNode, -1, Mat4(1.f), nameToJoint,
                             skeleton);
        finalizeHierarchyInverseBinds(skeleton);

        NodeWalk walk {
            .scene       = scene,
            .nameToJoint = &nameToJoint,
            .options     = &options,
            .out         = impl.get(),
        };
        visitNode(walk, scene->mRootNode, -1, std::string {}, -1, Mat4(1.f));

        for (unsigned a = 0; a < scene->mNumAnimations; ++a)
            impl->model.clips.push_back(
                convertAnimation(scene->mAnimations[a], nameToJoint));

        if (!options.lods.empty())
        {
            impl->error = buildLodChains(*impl, nameToJoint, options);
            if (!impl->error.empty())
            {
                impl->error =
                    "failed building LODs of '" + path + "': " + impl->error;
                result.mImpl = std::move(impl);
                return result;
            }
        }

        impl->valid  = true;
        result.mImpl = std::move(impl);
        return result;
    }

} // namespace FREYA_NAMESPACE
