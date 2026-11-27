import "./SparklineChart.scss";

export function SparklineChart({ values, variant }: {
  values: number[];
  variant?: "block" | "review";
}) {
  const max = Math.max(1, ...values);
  const points = values.map((v, i) => {
    const x = (i / Math.max(1, values.length - 1)) * 100;
    const y = 22 - (v / max) * 20;
    return `${x.toFixed(1)},${y.toFixed(1)}`;
  }).join(" ");

  return (
    <svg className={variant ? `spark spark-${variant}` : "spark"}
         viewBox="0 0 100 24" preserveAspectRatio="none" aria-hidden="true">
      {values.length > 0 && (
        <>
          <polygon points={`0,24 ${points} 100,24`} />
          <polyline points={points} />
        </>
      )}
    </svg>
  );
}
