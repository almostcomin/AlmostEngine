#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"

// http://www.alextardif.com/HistogramLuminance.html

#define NUM_HISTOGRAM_BINS 256

ConstantBuffer<interop::ComputeExposureConstants> Constants : register(b0);

groupshared float HistogramShared[NUM_HISTOGRAM_BINS];

[RootSignature(BindlessRootSignature)]
[numthreads(NUM_HISTOGRAM_BINS, 1, 1)]
void main(uint groupIndex : SV_GroupIndex)
{
    ByteAddressBuffer inputHistogram = ResourceDescriptorHeap[Constants.inputHistogramBufferDI];
    Texture2D<float> prevExposureTex = ResourceDescriptorHeap[Constants.inputPrevExposureTextureDI];
    RWTexture2D<float> luminanceOutput = ResourceDescriptorHeap[Constants.outputAvgLuminanceTextureDI];
    RWTexture2D<float> exposureOut = ResourceDescriptorHeap[Constants.outputExposureTextureDI];
    RWTexture2D<float> exposureRatioOut = ResourceDescriptorHeap[Constants.outputExposureRatioTextureDI];
    RWStructuredBuffer<interop::TonemappingStatsBuffer> statsBuffer = ResourceDescriptorHeap[Constants.outputStatsBufferDI];
    
    float countForThisBin = (float)inputHistogram.Load(groupIndex * 4);
    HistogramShared[groupIndex] = countForThisBin * (float)groupIndex;
    
    GroupMemoryBarrierWithGroupSync();

    // Parallel reduction: 128 -> 64 -> 32 -> 16 -> 8 -> 4 -> 2 -> 1
    [unroll]
    for (uint histogramSampleIndex = (NUM_HISTOGRAM_BINS >> 1); histogramSampleIndex > 0; histogramSampleIndex >>= 1)
    {
        if (groupIndex < histogramSampleIndex)
        {
            HistogramShared[groupIndex] += HistogramShared[groupIndex + histogramSampleIndex];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (groupIndex == 0)
    {
        float prevExposure = prevExposureTex[uint2(0, 0)];
        float avgBin = 0.0;
        float newLuminance;
        
        if (Constants.autoExposure)
        {            
            // HistogramShared[0] = SUM(count_i * i)
            // countForThisBin = count of bin 0, discarded pixels
            // Substract 1 because bin 0 is ignored
            avgBin = (HistogramShared[0] / max((float)Constants.pixelCount - countForThisBin, 1.0)) - 1.0;
                
            float targetLuminance = exp2(((avgBin / 254.0) * Constants.logLuminanceRange) + Constants.minLogLuminance);
            targetLuminance /= max(prevExposure, 1e-8);
        
            float oldLuminance = luminanceOutput[uint2(0, 0)];
            float adaptionSpeed = targetLuminance > oldLuminance ?
                Constants.adaptionSpeedUp : Constants.adaptionSpeedDown;

            newLuminance = oldLuminance + (targetLuminance - oldLuminance) * (1 - exp(-Constants.timeDelta * adaptionSpeed));        
        }
        else
        {
            // EV100 -> middle gray luminance (nits, ISO-100): L = 0.125 * 2^EV100
            newLuminance = 0.125 * exp2(Constants.EV100);
        }
        float exposure = Constants.middleGray / max(newLuminance, 1e-8);
        
        luminanceOutput[uint2(0, 0)] = newLuminance;
        exposureOut[uint2(0, 0)] = exposure;
        exposureRatioOut[uint2(0, 0)] = exposure / prevExposure; // what the tonemapper multiplies by
                
        // Output stats
        statsBuffer[0].avgLuminance = newLuminance;
        statsBuffer[0].avgBin = avgBin;
    }
}
