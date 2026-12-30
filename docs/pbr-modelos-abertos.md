# Modelos 3D abertos para cenários de PBR

Levantamento de 30/12/2026. Confira a licença na página do próprio asset antes
de redistribuir.

## Modelos de teste (Khronos glTF Sample Assets)

[Repositório](https://github.com/KhronosGroup/glTF-Sample-Assets). Cada modelo
tem sua própria licença; as abaixo vêm do `metadata.json` de cada um.

**Em uso no `PbrShowcase`**

| Modelo | O que testa | Licença |
|---|---|---|
| MetalRoughSpheres | Grade metalness x roughness | CC-BY 4.0 |
| WaterBottle | Asset real com metal e plástico | CC0 |
| NormalTangentTest | Normal map e tangentes | CC0 |
| NormalTangentMirrorTest | UVs espelhadas (bug B7) | CC-BY 4.0 |
| ClearCoatTest | Clearcoat | CC-BY 4.0 |
| EmissiveStrengthTest | Emissivo sem textura (bug B8) | CC-BY 4.0 |
| TransmissionTest | Vidro | CC0 |

**Candidatos para as próximas fases** (licença mista CC0 e CC-BY, ver a pasta;
ainda não testados na Freya)

| Modelo | Fase do plano |
|---|---|
| CompareRoughness, CompareMetallic | 2: energia |
| ClearCoatCarPaint | 2: clearcoat |
| SpecularTest | 2: F0 |
| AnisotropyStrengthTest, SheenTestGrid | 6: materiais novos |
| AntiqueCamera | Asset real (tem marca registrada da UX3D) |

**Ressalva**: `DamagedHelmet`, usado no `SsaoDebug`, tem parte **CC-BY-NC**.
Serve enquanto o uso não for comercial.

**Evitar**

- `MetalRoughSpheresNoTextures`: as esferas têm 0,7 mm e somem ao lado dos
  rótulos no enquadramento automático.

## Cenas e bibliotecas

| Fonte | Conteúdo | Licença | Verificação |
|---|---|---|---|
| [Poly Haven](https://polyhaven.com/license) | HDRIs, texturas, modelos | CC0 | Confirmada |
| [ambientCG](https://docs.ambientcg.com/license/) | Materiais PBR, HDRIs | CC0 | Confirmada |
| [Amazon Lumberyard Bistro](https://developer.nvidia.com/orca/amazon-lumberyard-bistro) | Cena grande, interior e exterior (FBX) | CC-BY 4.0 | Confirmada |
| [Intel Sponza](https://www.intel.com/content/www/us/en/developer/topic-technology/graphics-research/samples.html) | Cena PBR moderna (USD, Blender) | Incerta: fontes divergem | Conferir no download |
| [McGuire Archive](https://casual-effects.com/data) | Modelos de pesquisa clássicos | Varia por modelo | Conferir por modelo |
| [Stanford 3D Scanning](https://graphics.stanford.edu/data/3Dscanrep/) | Scans densos | Varia; alguns só para pesquisa | Fonte secundária |
| [Kenney](https://kenney.nl/support), Quaternius | Props estilizados, low poly | CC0 | Fontes secundárias |

A Sponza da Crytek não pode ser redistribuída (ver
`Examples/SponzaShowcase/Resources/Models/README.md`).

## Cenários sugeridos

- **Interior com muitas luzes**: Bistro (interior). Area lights, clearcoat,
  vidro.
- **Exterior com sol**: Bistro (exterior) ou Intel Sponza com HDRI do Poly Haven.
- **Materiais de perto**: esferas com materiais do ambientCG (metal escovado,
  madeira, tecido) para aliasing especular e, depois, anisotropia e sheen.
